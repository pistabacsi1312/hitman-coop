// Everything HITMAN Co-op draws: the overlay over the game (name tag, marks, radar, compass, HUD,
// notifications, countdown, mission summary) and the CO-OP window. Render thread; what it shows of
// the game thread's state is copied under m_StatusMutex.
#include "HitmanCoop.h"
#include "BlackBox.h"
#include "CrashTrace.h"
#include "CrashGuards.h"
#include "GameTweaks.h"
#include "PoseHook.h"
#include "WorldScript.h"
#include "CoopText.h"
#include "CrashGuards.h"
#include "GamePause.h"
#include "Log.h"

#include <Windows.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <sstream>

#include "IconsMaterialDesign.h"
#include "OnlineWatch.h"
#include "SteamLink.h"
#include "UiKit.h"

namespace {
    // Good and bad news: green and red, or blue and orange for colour-blind players.
    struct Palette {
        ImVec4 good, bad;
        ImU32 danger;
    };

    Palette Colours(bool p_ColourBlind) {
        if (p_ColourBlind)
            return { ImVec4(0.40f, 0.68f, 0.98f, 1.f), ImVec4(0.97f, 0.60f, 0.24f, 1.f), IM_COL32(255, 140, 20, 255) };

        return { Kit::c_Good, Kit::c_Bad, IM_COL32(255, 70, 60, 255) };
    }

    ImU32 WithAlpha(ImU32 p_Colour, int p_Alpha) { return (p_Colour & ~IM_COL32_A_MASK) | (static_cast<ImU32>(std::clamp(p_Alpha, 0, 255)) << IM_COL32_A_SHIFT); }

    ImU32 FromRgb(uint32_t p_Rgb, int p_Alpha) { return IM_COL32((p_Rgb >> 16) & 0xFF, (p_Rgb >> 8) & 0xFF, p_Rgb & 0xFF, std::clamp(p_Alpha, 0, 255)); }

    // Where a world point is on screen. Off screen (or behind the camera, found by the point
    // mirrored through the camera, which projects the opposite way) it still gives the direction.
    bool PlaceOnScreen(const coop::Vec3& p_At, const coop::Vec3& p_Camera, ImVec2& p_Out, bool& p_OnScreen) {
        const ImGuiViewport* s_View = ImGui::GetMainViewport();
        const ImVec2 s_Centre(s_View->Pos.x + s_View->Size.x * 0.5f, s_View->Pos.y + s_View->Size.y * 0.5f);
        SVector2 s_Screen;

        if (SDK()->WorldToScreen(SVector3(p_At.x, p_At.y, p_At.z), s_Screen)) {
            p_Out = ImVec2(s_View->Pos.x + s_Screen.x, s_View->Pos.y + s_Screen.y);
            p_OnScreen = p_Out.x > s_View->Pos.x + 24.f && p_Out.x < s_View->Pos.x + s_View->Size.x - 24.f &&
                p_Out.y > s_View->Pos.y + 24.f && p_Out.y < s_View->Pos.y + s_View->Size.y - 24.f;
            return true;
        }

        const coop::Vec3 s_Mirror = p_Camera + (p_Camera - p_At);

        if (!SDK()->WorldToScreen(SVector3(s_Mirror.x, s_Mirror.y, s_Mirror.z), s_Screen))
            return false;

        p_Out = ImVec2(s_Centre.x - (s_View->Pos.x + s_Screen.x - s_Centre.x), s_Centre.y - (s_View->Pos.y + s_Screen.y - s_Centre.y));
        p_OnScreen = false;
        return true;
    }

    // The partner's silhouette while our Instinct is held: every limb of their stand-in in soft
    // purple light, over everything (through walls, as a target shows in Instinct), sized by how
    // far it is and never thinner than a couple of pixels, so it shows from across the map too.
    void DrawSilhouette(ImDrawList* p_List, const SdkWorld::Overlay& p_Overlay, float p_Alpha) {
        const auto& s_Bones = p_Overlay.partnerBones;
        const auto& s_Parents = p_Overlay.partnerParents;
        const ImVec2 s_Origin = ImGui::GetMainViewport()->Pos;
        std::vector<ImVec2> s_Screen(s_Bones.size());
        std::vector<char> s_Ok(s_Bones.size(), 0);

        for (size_t i = 0; i < s_Bones.size(); ++i) {
            SVector2 s_P;
            if (SDK()->WorldToScreen(SVector3(s_Bones[i].x, s_Bones[i].y, s_Bones[i].z), s_P)) {
                s_Screen[i] = ImVec2(s_Origin.x + s_P.x, s_Origin.y + s_P.y);
                s_Ok[i] = 1;
            }
        }

        // Pixels per metre at the partner's distance: half a metre straight up from their pelvis.
        const coop::Vec3 s_Mid = s_Bones[std::min<size_t>(1, s_Bones.size() - 1)];
        const coop::Vec3 s_Up { s_Mid.x, s_Mid.y, s_Mid.z + 0.5f };
        SVector2 s_A, s_B;
        float s_Ppm = 40.f;

        if (SDK()->WorldToScreen(SVector3(s_Mid.x, s_Mid.y, s_Mid.z), s_A) && SDK()->WorldToScreen(SVector3(s_Up.x, s_Up.y, s_Up.z), s_B))
            s_Ppm = std::sqrt((s_B.x - s_A.x) * (s_B.x - s_A.x) + (s_B.y - s_A.y) * (s_B.y - s_A.y)) * 2.f;

        // Only the body: the rig's helper bones (an aim point 1.4 m off, say) and the line from the
        // ground origin up to the pelvis aren't drawn.
        const coop::Vec3 s_Feet = p_Overlay.partnerFeet;
        std::vector<char> s_Body(s_Bones.size(), 0);

        for (size_t i = 0; i < s_Bones.size(); ++i) {
            const float s_Dx = s_Bones[i].x - s_Mid.x, s_Dy = s_Bones[i].y - s_Mid.y, s_Dz = s_Bones[i].z - s_Feet.z;
            s_Body[i] = s_Dx * s_Dx + s_Dy * s_Dy < 0.9f * 0.9f && s_Dz > -0.2f && s_Dz < 2.1f;
        }

        const float s_Core = std::clamp(0.036f * s_Ppm, 1.5f, 12.f);
        struct Pass {
            float radius;
            ImVec4 colour;
        };
        const Pass s_Passes[] = {
            { std::max(s_Core * 2.2f, 4.f), ImVec4(0.60f, 0.30f, 1.f, 0.12f) },
            { std::max(s_Core * 1.45f, 2.5f), ImVec4(0.68f, 0.42f, 1.f, 0.30f) },
            { s_Core, ImVec4(0.84f, 0.68f, 1.f, 0.85f) },
        };

        for (const Pass& s_Pass : s_Passes) {
            const ImU32 s_Col = Kit::Col(s_Pass.colour, p_Alpha);

            for (size_t i = 0; i < s_Bones.size() && i < s_Parents.size(); ++i) {
                const int32_t s_P = s_Parents[i];

                if (s_P <= 0 || !s_Ok[i] || !s_Ok[s_P] || !s_Body[i] || !s_Body[s_P])
                    continue;

                const float s_Len = coop::Distance(s_Bones[i], s_Bones[s_P]);

                if (s_Len < 0.03f || s_Len > 0.65f)
                    continue;

                p_List->AddLine(s_Screen[s_P], s_Screen[i], s_Col, s_Pass.radius * 2.f);
                p_List->AddCircleFilled(s_Screen[i], s_Pass.radius, s_Col, 12);
            }

        }
    }

    // A figure from the partner's head to their feet in the silhouette's light, for when their
    // skeleton can't be read: a head, and a body tapering to the feet.
    void DrawFigure(ImDrawList* p_List, const SdkWorld::Overlay& p_Overlay, float p_Alpha) {
        const ImVec2 s_Origin = ImGui::GetMainViewport()->Pos;
        const coop::Vec3 s_Neck { p_Overlay.partnerHead.x, p_Overlay.partnerHead.y, p_Overlay.partnerHead.z - 0.18f };
        const coop::Vec3 s_Hips { p_Overlay.partnerFeet.x, p_Overlay.partnerFeet.y, p_Overlay.partnerFeet.z + 0.95f };
        SVector2 s_H, s_N, s_P, s_F;

        if (!SDK()->WorldToScreen(SVector3(p_Overlay.partnerHead.x, p_Overlay.partnerHead.y, p_Overlay.partnerHead.z), s_H) ||
            !SDK()->WorldToScreen(SVector3(s_Neck.x, s_Neck.y, s_Neck.z), s_N) || !SDK()->WorldToScreen(SVector3(s_Hips.x, s_Hips.y, s_Hips.z), s_P) ||
            !SDK()->WorldToScreen(SVector3(p_Overlay.partnerFeet.x, p_Overlay.partnerFeet.y, p_Overlay.partnerFeet.z), s_F))
            return;

        const float s_Ppm = std::max(1.f, std::fabs(s_F.y - s_H.y) / std::max(0.5f, p_Overlay.partnerHead.z - p_Overlay.partnerFeet.z));
        const ImVec2 h(s_Origin.x + s_H.x, s_Origin.y + s_H.y), n(s_Origin.x + s_N.x, s_Origin.y + s_N.y), pl(s_Origin.x + s_P.x, s_Origin.y + s_P.y),
            f(s_Origin.x + s_F.x, s_Origin.y + s_F.y);
        const float s_Core = std::clamp(0.07f * s_Ppm, 1.5f, 16.f);
        const ImVec4 s_Cols[] = { ImVec4(0.60f, 0.30f, 1.f, 0.12f), ImVec4(0.68f, 0.42f, 1.f, 0.30f), ImVec4(0.84f, 0.68f, 1.f, 0.85f) };
        const float s_Grow[] = { 2.2f, 1.45f, 1.f };

        for (int i = 0; i < 3; ++i) {
            const ImU32 c = Kit::Col(s_Cols[i], p_Alpha);
            const float r = s_Core * s_Grow[i];
            p_List->AddLine(n, pl, c, r * 2.6f);
            p_List->AddLine(pl, f, c, r * 1.8f);
            p_List->AddCircleFilled(h, std::max(r * 1.5f, 0.11f * s_Ppm * s_Grow[i]), c, 24);
        }
    }

    // What is drawn over the game is measured for a screen whose body text is this big, and grows and shrinks with
    // the screen from there (OverScale).
    constexpr float c_OverText = 18.f;
    float OverScale(float p_Setting) { return p_Setting * Kit::Body() / c_OverText; }

    // Words over the game, dark all round them: they must read over a white wall too.
    void OverWords(ImDrawList* p_List, ImFont* p_Font, float p_Size, ImVec2 p_At, ImU32 p_Colour, const std::string& p_Text) {
        p_At = ImVec2(std::floor(p_At.x), std::floor(p_At.y));
        const ImU32 s_Dark = IM_COL32(10, 11, 13, ((p_Colour >> IM_COL32_A_SHIFT) & 0xFF) * 5 / 8);
        const float o = p_Size > 22.f ? 2.f : 1.f;

        for (const ImVec2& d : { ImVec2(o, 0.f), ImVec2(-o, 0.f), ImVec2(0.f, o), ImVec2(0.f, -o), ImVec2(o, o * 1.5f) })
            p_List->AddText(p_Font, p_Size, ImVec2(p_At.x + d.x, p_At.y + d.y), s_Dark, p_Text.c_str());

        p_List->AddText(p_Font, p_Size, p_At, p_Colour, p_Text.c_str());
    }

    // Text centred above a point, with a shadow, at a size (1: c_OverText).
    void TextShadowed(ImDrawList* p_List, ImVec2 p_At, ImU32 p_Colour, const std::string& p_Text, float p_Scale = 1.f) {
        ImFont* s_Font = Kit::Font(Kit::Weight::Medium);
        const float s_Size = std::floor(c_OverText * p_Scale + 0.5f);
        const ImVec2 s_Extent = s_Font->CalcTextSizeA(s_Size, FLT_MAX, 0.f, p_Text.c_str());
        const ImVec2 s_Pos(p_At.x - s_Extent.x * 0.5f, p_At.y - s_Extent.y);
        OverWords(p_List, s_Font, s_Size, s_Pos, p_Colour, p_Text);
    }

    // An arrow on the screen's edge, pointing the way to something off screen. Kept off the top 120
    // px, where the game lists the objectives (and the HUD starts).
    void EdgeArrow(ImDrawList* p_List, ImVec2 p_Towards, ImU32 p_Colour, const std::string& p_Text, float p_Scale) {
        // A slim chevron on the screen's edge pointing the way, breathing gently, with a small
        // label inside it. Kept off the top 120 px, where the game lists the objectives.
        const ImGuiViewport* s_View = ImGui::GetMainViewport();
        const ImVec2 s_Centre(s_View->Pos.x + s_View->Size.x * 0.5f, s_View->Pos.y + s_View->Size.y * 0.5f);
        ImVec2 s_Dir(p_Towards.x - s_Centre.x, p_Towards.y - s_Centre.y);
        const float s_Len = std::sqrt(s_Dir.x * s_Dir.x + s_Dir.y * s_Dir.y);
        s_Dir = s_Len < 1.f ? ImVec2(0.f, 1.f) : ImVec2(s_Dir.x / s_Len, s_Dir.y / s_Len);
        const float s_HalfW = s_View->Size.x * 0.5f - 46.f;
        const float s_HalfH = s_Dir.y < 0.f ? s_View->Size.y * 0.5f - 120.f : s_View->Size.y * 0.5f - 46.f;
        const float s_T = std::min(s_HalfW / std::max(std::fabs(s_Dir.x), 1e-3f), s_HalfH / std::max(std::fabs(s_Dir.y), 1e-3f));
        const float s_Breath = 1.f + 0.12f * std::sin(static_cast<float>(ImGui::GetTime()) * 2.4f);
        const ImVec2 s_At(s_Centre.x + s_Dir.x * s_T, s_Centre.y + s_Dir.y * s_T);
        const ImVec2 s_Side(-s_Dir.y, s_Dir.x);
        const float s_Size = 9.f * p_Scale * s_Breath;
        const ImVec2 s_Tip(s_At.x + s_Dir.x * s_Size, s_At.y + s_Dir.y * s_Size);
        const ImVec2 s_A(s_At.x - s_Dir.x * s_Size * 0.2f + s_Side.x * s_Size, s_At.y - s_Dir.y * s_Size * 0.2f + s_Side.y * s_Size);
        const ImVec2 s_B(s_At.x - s_Dir.x * s_Size * 0.2f - s_Side.x * s_Size, s_At.y - s_Dir.y * s_Size * 0.2f - s_Side.y * s_Size);
        const ImU32 s_Shadow = IM_COL32(0, 0, 0, ((p_Colour >> IM_COL32_A_SHIFT) & 0xFF) / 2);
        p_List->AddLine(ImVec2(s_A.x + 1.f, s_A.y + 1.f), ImVec2(s_Tip.x + 1.f, s_Tip.y + 1.f), s_Shadow, 2.f * p_Scale);
        p_List->AddLine(ImVec2(s_Tip.x + 1.f, s_Tip.y + 1.f), ImVec2(s_B.x + 1.f, s_B.y + 1.f), s_Shadow, 2.f * p_Scale);
        p_List->AddLine(s_A, s_Tip, p_Colour, 2.f * p_Scale);
        p_List->AddLine(s_Tip, s_B, p_Colour, 2.f * p_Scale);
        p_List->AddCircleFilled(ImVec2(s_At.x - s_Dir.x * s_Size * 0.9f, s_At.y - s_Dir.y * s_Size * 0.9f), 1.7f * p_Scale, p_Colour, 12);
        TextShadowed(p_List, ImVec2(s_At.x - s_Dir.x * 24.f * p_Scale, s_At.y - s_Dir.y * 24.f * p_Scale + 6.f), p_Colour, p_Text, p_Scale * 0.84f);
    }

    // The partner's colour: theirs (or gold) while calm, orange when NPCs are wary of them, red when it's serious.
    ImU32 PartnerColour(const coop::SessionStatus& p_Status, int p_Alpha) {
        const int s_Threat = p_Status.peerStateKnown ? p_Status.peerState.threat : 0;

        if (s_Threat >= coop::Threat_Hunted)
            return IM_COL32(255, 80, 70, p_Alpha);

        if (s_Threat >= coop::Threat_AlertedLow)
            return IM_COL32(255, 150, 50, p_Alpha);

        const uint32_t s_Picked = p_Status.peerStateKnown ? p_Status.peerState.colour : 0;
        return s_Picked ? FromRgb(s_Picked, p_Alpha) : IM_COL32(190, 158, 245, p_Alpha); // purple, as their Instinct glow
    }

    // The game menu named by a player's status (EGameUIMenu + 1), or "".
    const char* MenuName(int p_Menu) {
        return p_Menu > 0 && p_Menu <= static_cast<int>(std::size(c_MenuNames)) ? c_MenuNames[p_Menu - 1] : "";
    }

    // Signal icons, over the partner's head.
    constexpr const char* c_SignalIcons[Signal_Count] = { ICON_MD_THUMB_UP, ICON_MD_PAN_TOOL, ICON_MD_SOS, ICON_MD_VISIBILITY };

}

std::string HitmanCoop::Hide(const std::string& p_Secret) const {
    return m_Streamer && !p_Secret.empty() ? std::string("(hidden)") : p_Secret;
}

// ---- Over the game ------------------------------------------------------------------------------

void HitmanCoop::DrawOverlay(const SdkWorld::Overlay& p_Overlay, const coop::SessionStatus& p_Status) {
    if (!p_Overlay.inMission || p_Overlay.hidden || !p_Status.synced)
        return;

    ImDrawList* s_List = ImGui::GetBackgroundDrawList();
    const float s_Scale = OverScale(m_OverlayScale);
    const Palette s_Palette = Colours(m_ColourBlind);
    const auto Dist = [&](float p_Metres) {
        char s_Text[24];
        std::snprintf(s_Text, sizeof(s_Text), m_Feet ? "%.0f ft" : "%.0f m", m_Feet ? p_Metres * 3.28084f : p_Metres);
        return std::string(s_Text);
    };

    // Their silhouette while our Instinct is on, fading in over a quarter second and breathing:
    // their whole skeleton, or (until it is known) a figure from their head to their feet.
    // Not drawn when the game's own Instinct glow shows them (it outlines their real body).
    if (p_Overlay.instinct && p_Overlay.partnerShown && m_ShowSilhouette && !p_Overlay.gameGlow) {
        if (m_InstinctSince < 0.0)
            m_InstinctSince = Now();

        const float s_In = static_cast<float>(std::clamp((Now() - m_InstinctSince) / 0.25, 0.0, 1.0));
        const float s_Alpha = s_In * (0.9f + 0.1f * std::sin(static_cast<float>(Now()) * 3.f));

        if (p_Overlay.partnerBones.size() > 2)
            DrawSilhouette(s_List, p_Overlay, s_Alpha);
        else
            DrawFigure(s_List, p_Overlay, s_Alpha);
    }
    else
        m_InstinctSince = -1.0;

    // The partner: their name over their head, or an arrow to them when they are off screen. Shown
    // even with name tags off while one of us looks for the other.
    if ((m_ShowNameTag || p_Overlay.pulse) && p_Overlay.partnerShown) {
        ImVec2 s_At;
        bool s_OnScreen = false;

        if (PlaceOnScreen(p_Overlay.partnerHead, p_Overlay.camera, s_At, s_OnScreen)) {
            std::string s_Text = p_Status.peerName + "  " + Dist(p_Overlay.partnerDistance);

            // A floor or more apart: which way.
            if (p_Overlay.partnerHeight > 2.5f)
                s_Text += "  " + Dist(p_Overlay.partnerHeight) + " up";
            else if (p_Overlay.partnerHeight < -2.5f)
                s_Text += "  " + Dist(-p_Overlay.partnerHeight) + " down";

            if (p_Status.peerStateKnown && (p_Status.peerState.flags & coop::PlayerFlag_Trespassing))
                s_Text += "  (trespassing)";

            if (p_Status.peerStateKnown && (p_Status.peerState.flags & coop::PlayerFlag_Away))
                s_Text += "  (away)";

            const float s_Pulse = p_Overlay.pulse ? 0.5f + 0.5f * std::sin(static_cast<float>(Now()) * 8.f) : 0.f;

            if (s_OnScreen) {
                // Faint up close, where the partner is plain to see.
                const int s_Alpha = p_Overlay.partnerDistance < 2.5f && !p_Overlay.pulse ? 110 : 235;
                const ImU32 s_Colour = PartnerColour(p_Status, s_Alpha);
                const float s_A = static_cast<float>(s_Alpha) / 255.f;

                // A slim chevron over their head that breathes, a dot with a soft ring that opens
                // out every few seconds, and above it their name with how
                // far they are (and a floor up or down) under it.
                const float s_T = static_cast<float>(Now());
                const float s_Bob = std::sin(s_T * 2.2f) * 1.6f * s_Scale;
                const float s_W = (5.5f + 4.f * s_Pulse) * s_Scale;
                const ImVec2 s_Tip(s_At.x, s_At.y - 8.f * s_Scale + s_Bob);
                const ImU32 s_Shadow = IM_COL32(0, 0, 0, s_Alpha / 2);

                for (int s_Pass = 0; s_Pass < 2; ++s_Pass) {
                    const float o = s_Pass == 0 ? 1.f : 0.f;
                    const ImU32 c = s_Pass == 0 ? s_Shadow : s_Colour;
                    s_List->AddLine(ImVec2(s_Tip.x - s_W + o, s_Tip.y - s_W * 0.85f + o), ImVec2(s_Tip.x + o, s_Tip.y + o), c, 1.8f * s_Scale);
                    s_List->AddLine(ImVec2(s_Tip.x + o, s_Tip.y + o), ImVec2(s_Tip.x + s_W + o, s_Tip.y - s_W * 0.85f + o), c, 1.8f * s_Scale);
                }

                const ImVec2 s_Dot(s_Tip.x, s_Tip.y - s_W * 1.7f);
                const float s_Ring = std::fmod(s_T, 2.6f) / 2.6f;
                s_List->AddCircleFilled(s_Dot, 1.7f * s_Scale, s_Colour, 12);
                s_List->AddCircle(s_Dot, (2.f + 10.f * s_Ring) * s_Scale, PartnerColour(p_Status, static_cast<int>(static_cast<float>(s_Alpha) * 0.55f * (1.f - s_Ring))), 24, 1.f);

                const float s_Base = 23.f * s_Scale;
                const std::string& s_Name = p_Status.peerName;
                std::string s_Info = Dist(p_Overlay.partnerDistance);

                if (p_Overlay.partnerHeight > 2.5f)
                    s_Info += "  " ICON_MD_ARROW_UPWARD " " + Dist(p_Overlay.partnerHeight);
                else if (p_Overlay.partnerHeight < -2.5f)
                    s_Info += "  " ICON_MD_ARROW_DOWNWARD " " + Dist(-p_Overlay.partnerHeight);

                if (p_Status.peerStateKnown && (p_Status.peerState.flags & coop::PlayerFlag_Trespassing))
                    s_Info += ", trespassing";

                if (p_Status.peerStateKnown && (p_Status.peerState.flags & coop::PlayerFlag_Away))
                    s_Info += ", away";

                ImFont* s_NameFont = Kit::Font(Kit::Weight::Bold);
                ImFont* s_InfoFont = Kit::Font(Kit::Weight::Regular);
                const float s_NameSize = std::floor(s_Base * 0.76f + 0.5f);
                const float s_InfoSize = std::floor(s_Base * 0.64f + 0.5f);
                const float s_NameW = s_NameFont->CalcTextSizeA(s_NameSize, FLT_MAX, 0.f, s_Name.c_str()).x;
                const float s_InfoW = s_InfoFont->CalcTextSizeA(s_InfoSize, FLT_MAX, 0.f, s_Info.c_str()).x;
                const float s_InfoY = s_Dot.y - 9.f * s_Scale - s_InfoSize;
                const float s_NameY = s_InfoY - 2.f * s_Scale - s_NameSize;
                OverWords(s_List, s_NameFont, s_NameSize, ImVec2(s_At.x - s_NameW * 0.5f, s_NameY), s_Colour, s_Name);
                OverWords(s_List, s_InfoFont, s_InfoSize, ImVec2(s_At.x - s_InfoW * 0.5f, s_InfoY), Kit::Col(Kit::c_Paper, s_A * 0.95f), s_Info);
                float s_Above = s_NameY - 3.f * s_Scale;

                if (!p_Overlay.partnerDisguise.empty() && p_Overlay.partnerDisguise != "their suit" && p_Overlay.partnerDistance > 2.5f) {
                    TextShadowed(s_List, ImVec2(s_At.x, s_Above), IM_COL32(220, 220, 220, s_Alpha * 2 / 3), "as " + p_Overlay.partnerDisguise, s_Scale * 0.8f);
                    s_Above -= c_OverText * s_Scale * 0.9f;
                }

                // Their signal, a big icon that rises and fades.
                if (p_Overlay.signal >= 0 && p_Overlay.signal < Signal_Count) {
                    const int s_SignalAlpha = static_cast<int>(255.f * std::clamp(4.f - p_Overlay.signalAge, 0.f, 1.f));
                    const ImU32 s_SignalColour = p_Overlay.signal == Signal_Help ? WithAlpha(s_Palette.danger, s_SignalAlpha) :
                        PartnerColour(p_Status, s_SignalAlpha);
                    TextShadowed(s_List, ImVec2(s_At.x, s_Above - 6.f - p_Overlay.signalAge * 6.f), s_SignalColour,
                        std::string(c_SignalIcons[p_Overlay.signal]) + " " + c_SignalWords[p_Overlay.signal], s_Scale * 1.6f);
                }

                if (p_Overlay.pulse)
                    s_List->AddCircle(s_At, (18.f + 30.f * s_Pulse) * s_Scale, PartnerColour(p_Status, static_cast<int>(200 * (1.f - s_Pulse))), 32, 3.f);
            }
            else
                EdgeArrow(s_List, s_At, PartnerColour(p_Status, 235), s_Text, s_Scale);
        }
    }

    if (!m_ShowMarks)
        return;

    const uint32_t s_Ours = m_ColourSetting;

    for (const auto& s_Mark : p_Overlay.marks) {
        ImVec2 s_At;
        bool s_OnScreen = false;

        if (!PlaceOnScreen(s_Mark.pos, p_Overlay.camera, s_At, s_OnScreen))
            continue;

        // Fades over its last 3 s; pulses as it appears (a danger mark keeps pulsing).
        const float s_Left = p_Overlay.markSeconds - s_Mark.age;
        const int s_Alpha = static_cast<int>(255.f * std::clamp(s_Left / 3.f, 0.f, 1.f));
        const ImU32 s_Colour = s_Mark.danger ? WithAlpha(s_Palette.danger, s_Alpha) : s_Mark.ours ? FromRgb(s_Ours ? s_Ours : 0x6EC8FF, s_Alpha) :
            PartnerColour(p_Status, s_Alpha);
        const std::string s_Text = std::string(s_Mark.danger ? "DANGER: " : s_Mark.target ? "TARGET: " : "") + s_Mark.label + "  " + Dist(s_Mark.distance);

        if (!s_OnScreen) {
            EdgeArrow(s_List, s_At, s_Colour, s_Text, s_Scale);
            continue;
        }

        const float s_Beat = s_Mark.danger ? 4.f * std::fabs(std::sin(s_Mark.age * 6.f)) : 0.f;
        const float s_Size = (9.f + s_Beat + (s_Mark.age < 1.f ? 8.f * (1.f - s_Mark.age) : 0.f)) * s_Scale;
        s_List->AddQuadFilled(ImVec2(s_At.x, s_At.y - s_Size), ImVec2(s_At.x + s_Size, s_At.y), ImVec2(s_At.x, s_At.y + s_Size),
            ImVec2(s_At.x - s_Size, s_At.y), s_Colour);
        s_List->AddQuad(ImVec2(s_At.x, s_At.y - s_Size - 3.f), ImVec2(s_At.x + s_Size + 3.f, s_At.y), ImVec2(s_At.x, s_At.y + s_Size + 3.f),
            ImVec2(s_At.x - s_Size - 3.f, s_At.y), IM_COL32(0, 0, 0, s_Alpha / 2), 2.f);

        if (s_Mark.target)
            s_List->AddCircle(s_At, s_Size + 7.f, s_Colour, 24, 2.f);

        TextShadowed(s_List, ImVec2(s_At.x, s_At.y - s_Size - 4.f), s_Colour, s_Text, s_Scale);
    }
}

// A small radar by the HUD: the partner, marks (and targets, if asked) around our 47, turned with the camera.
void HitmanCoop::DrawRadar(const SdkWorld::Overlay& p_Overlay, const coop::SessionStatus& p_Status, float p_Top) {
    if (!m_ShowRadar || !p_Overlay.inMission || p_Overlay.hidden || !p_Status.synced)
        return;

    // Flat directions: forward (up on the radar) and the screen's right.
    coop::Vec3 s_Fwd { p_Overlay.cameraForward.x, p_Overlay.cameraForward.y, 0.f };
    coop::Vec3 s_Right { p_Overlay.cameraRight.x, p_Overlay.cameraRight.y, 0.f };
    const float s_FwdLen = coop::Length(s_Fwd), s_RightLen = coop::Length(s_Right);

    if (s_FwdLen < 1e-3f || s_RightLen < 1e-4f)
        return;

    s_Fwd = s_Fwd * (1.f / s_FwdLen);
    s_Right = s_Right * (1.f / s_RightLen);

    const ImGuiViewport* s_View = ImGui::GetMainViewport();
    const float s_Hud = OverScale(m_HudScale);
    const float s_Radius = 50.f * s_Hud * m_RadarSize;
    const bool s_Left = m_HudCorner == 1 || m_HudCorner == 3;
    const bool s_Bottom = m_HudCorner >= 2;
    const ImVec2 s_Centre(s_Left ? s_View->Pos.x + 20.f + s_Radius : s_View->Pos.x + s_View->Size.x - 20.f - s_Radius,
        s_Bottom ? p_Top - 12.f - s_Radius : p_Top + 12.f + s_Radius);
    static constexpr float c_Ranges[] = { 25.f, 50.f, 100.f };
    const float s_Range = c_Ranges[std::clamp(m_RadarRange, 0, 2)];
    const Palette s_Palette = Colours(m_ColourBlind);

    ImDrawList* s_List = ImGui::GetBackgroundDrawList();
    // A quiet disc: dark glass, a hairline rim, a faint half-range ring, and a small red tick ahead.
    s_List->AddCircleFilled(s_Centre, s_Radius, Kit::Col(Kit::c_Back, m_HudOpacity > 0.f ? std::pow(m_HudOpacity, 0.55f) * 0.9f : 0.f), 64);
    s_List->AddCircle(s_Centre, s_Radius, IM_COL32(255, 255, 255, 55), 64, 1.f);
    s_List->AddCircle(s_Centre, s_Radius * 0.5f, IM_COL32(255, 255, 255, 22), 48, 1.f);
    s_List->AddLine(ImVec2(s_Centre.x, s_Centre.y - s_Radius), ImVec2(s_Centre.x, s_Centre.y - s_Radius + 5.f * s_Hud), Kit::Col(Kit::c_RedHi), 2.f);
    // Our 47: a small chevron pointing the way we look.
    const float s_Me = 3.5f * s_Hud;
    s_List->AddTriangleFilled(ImVec2(s_Centre.x, s_Centre.y - s_Me * 1.4f), ImVec2(s_Centre.x - s_Me, s_Centre.y + s_Me),
        ImVec2(s_Centre.x + s_Me, s_Centre.y + s_Me), IM_COL32(255, 255, 255, 210));

    char s_RangeText[24];
    std::snprintf(s_RangeText, sizeof(s_RangeText), m_Feet ? "%.0f ft" : "%.0f m", m_Feet ? s_Range * 3.28084f : s_Range);
    {
        const float s_Fs = std::floor(c_OverText * s_Hud * 0.76f + 0.5f);
        ImFont* s_Font = Kit::Font(Kit::Weight::Medium);
        const float s_W = s_Font->CalcTextSizeA(s_Fs, FLT_MAX, 0.f, s_RangeText).x;
        s_List->AddText(s_Font, s_Fs, ImVec2(s_Centre.x - s_W * 0.5f, s_Centre.y + s_Radius - s_Fs - 4.f), Kit::Col(Kit::c_Muted, 0.9f), s_RangeText);
    }

    const auto Plot = [&](const coop::Vec3& p_At, ImU32 p_Colour, float p_Size, int p_Shape) {
        const coop::Vec3 s_D { p_At.x - p_Overlay.local.x, p_At.y - p_Overlay.local.y, 0.f };
        float s_X = coop::Dot(s_D, s_Right) / s_Range, s_Y = coop::Dot(s_D, s_Fwd) / s_Range;
        const float s_Len = std::sqrt(s_X * s_X + s_Y * s_Y);

        // Out of range: held on the rim, smaller.
        if (s_Len > 0.92f) {
            s_X *= 0.92f / s_Len;
            s_Y *= 0.92f / s_Len;
            p_Size *= 0.7f;
        }

        const ImVec2 s_P(s_Centre.x + s_X * s_Radius, s_Centre.y - s_Y * s_Radius);

        if (p_Shape == 1)
            s_List->AddQuadFilled(ImVec2(s_P.x, s_P.y - p_Size), ImVec2(s_P.x + p_Size, s_P.y), ImVec2(s_P.x, s_P.y + p_Size),
                ImVec2(s_P.x - p_Size, s_P.y), p_Colour);
        else if (p_Shape == 2)
            s_List->AddCircle(s_P, p_Size, p_Colour, 16, 2.f);
        else
            s_List->AddCircleFilled(s_P, p_Size, p_Colour, 16);

        return s_P;
    };

    for (const auto& s_Target : p_Overlay.targets)
        Plot(s_Target, IM_COL32(230, 30, 40, 200), 3.5f * s_Hud, 2);

    const uint32_t s_Ours = m_ColourSetting;

    for (const auto& s_Mark : p_Overlay.marks)
        Plot(s_Mark.ground, s_Mark.danger ? s_Palette.danger : s_Mark.ours ? FromRgb(s_Ours ? s_Ours : 0x6EC8FF, 220) : PartnerColour(p_Status, 220), 3.2f * s_Hud, 1);

    if (p_Overlay.partnerShown) {
        const ImVec2 s_P = Plot(p_Overlay.partnerFeet, PartnerColour(p_Status, 240), 3.5f * s_Hud, 0);
        s_List->AddCircle(s_P, 6.f * s_Hud, PartnerColour(p_Status, 90), 20, 1.f);

        // Above or below us: a tick that says which.
        if (p_Overlay.partnerHeight > 2.5f)
            s_List->AddTriangleFilled(ImVec2(s_P.x, s_P.y - 12.f), ImVec2(s_P.x - 4.f, s_P.y - 7.f), ImVec2(s_P.x + 4.f, s_P.y - 7.f),
                IM_COL32(255, 255, 255, 220));
        else if (p_Overlay.partnerHeight < -2.5f)
            s_List->AddTriangleFilled(ImVec2(s_P.x, s_P.y + 12.f), ImVec2(s_P.x - 4.f, s_P.y + 7.f), ImVec2(s_P.x + 4.f, s_P.y + 7.f),
                IM_COL32(255, 255, 255, 220));
    }
}

// A compass strip at the top of the screen: which way the partner and the marks are.
void HitmanCoop::DrawCompass(const SdkWorld::Overlay& p_Overlay, const coop::SessionStatus& p_Status) {
    if (!m_ShowCompass || !p_Overlay.inMission || p_Overlay.hidden || !p_Status.synced)
        return;

    coop::Vec3 s_Fwd { p_Overlay.cameraForward.x, p_Overlay.cameraForward.y, 0.f };
    coop::Vec3 s_Right { p_Overlay.cameraRight.x, p_Overlay.cameraRight.y, 0.f };

    if (coop::Length(s_Fwd) < 1e-3f || coop::Length(s_Right) < 1e-4f)
        return;

    s_Fwd = s_Fwd * (1.f / coop::Length(s_Fwd));
    s_Right = s_Right * (1.f / coop::Length(s_Right));

    const ImGuiViewport* s_View = ImGui::GetMainViewport();
    const float s_Hud = OverScale(m_HudScale);
    const float s_Width = 420.f * s_Hud, s_Height = 22.f * s_Hud;
    const ImVec2 s_Min(s_View->Pos.x + (s_View->Size.x - s_Width) * 0.5f, s_View->Pos.y + 14.f);
    const ImVec2 s_Max(s_Min.x + s_Width, s_Min.y + s_Height);
    ImDrawList* s_List = ImGui::GetBackgroundDrawList();
    s_List->AddRectFilled(s_Min, s_Max, Kit::Col(Kit::c_Back, m_HudOpacity > 0.f ? std::pow(m_HudOpacity, 0.55f) : 0.f), s_Height * 0.5f);
    s_List->AddLine(ImVec2((s_Min.x + s_Max.x) * 0.5f, s_Min.y), ImVec2((s_Min.x + s_Max.x) * 0.5f, s_Max.y), IM_COL32(255, 255, 255, 120), 1.f);

    // Bearing, -90 to 90 degrees across the strip; behind us held at its ends.
    const auto Place = [&](const coop::Vec3& p_At, ImU32 p_Colour, const char* p_Label) {
        const coop::Vec3 s_D { p_At.x - p_Overlay.local.x, p_At.y - p_Overlay.local.y, 0.f };
        const float s_Angle = std::atan2(coop::Dot(s_D, s_Right), coop::Dot(s_D, s_Fwd));
        const float s_T = std::clamp(s_Angle / 3.14159265f * 2.f, -1.f, 1.f);
        const ImVec2 s_P((s_Min.x + s_Max.x) * 0.5f + s_T * (s_Width * 0.5f - 10.f), (s_Min.y + s_Max.y) * 0.5f);
        s_List->AddCircleFilled(s_P, 5.f * s_Hud, p_Colour, 16);

        if (p_Label)
            TextShadowed(s_List, ImVec2(s_P.x, s_Max.y + c_OverText * s_Hud + 2.f), p_Colour, p_Label, s_Hud * 0.9f);
    };

    for (const auto& s_Mark : p_Overlay.marks)
        Place(s_Mark.ground, s_Mark.danger ? Colours(m_ColourBlind).danger : s_Mark.ours ? FromRgb(m_ColourSetting ? m_ColourSetting.load() : 0x6EC8FF, 230) :
            PartnerColour(p_Status, 230), nullptr);

    if (p_Overlay.partnerShown)
        Place(p_Overlay.partnerFeet, PartnerColour(p_Status, 255), p_Status.peerName.c_str());
}

// The 3-2-1 countdown, big in the middle of the screen, then GO.
void HitmanCoop::DrawCountdown() {
    double s_End;

    {
        std::lock_guard s_Lock(m_StatusMutex);
        s_End = m_OverlayCountdownEnd;
    }

    const double s_Left = s_End - Now();

    if (s_End < 0.0 || s_Left < -1.2 || s_Left > 10.0)
        return;

    const ImGuiViewport* s_View = ImGui::GetMainViewport();
    const bool s_Go = s_Left <= 0.0;
    const std::string s_Text = s_Go ? "GO!" : std::to_string(static_cast<int>(std::ceil(s_Left)));
    const float s_Phase = static_cast<float>(s_Go ? -s_Left : std::ceil(s_Left) - s_Left); // 0 as each number appears
    const int s_Alpha = static_cast<int>(255.f * std::clamp(s_Go ? 1.2f - s_Phase : 1.f, 0.f, 1.f));
    TextShadowed(ImGui::GetForegroundDrawList(), ImVec2(s_View->Pos.x + s_View->Size.x * 0.5f, s_View->Pos.y + s_View->Size.y * 0.38f),
        s_Go ? IM_COL32(120, 255, 140, s_Alpha) : IM_COL32(255, 210, 80, s_Alpha), s_Text, OverScale(5.f - 1.5f * s_Phase));
}

// ---- The pause screen ---------------------------------------------------------------------------
// While the partner's menu holds our game (or the mission waits for them to load in): the screen
// dimmed, a faint red round its edge, and a card in the middle: what is going on, and who we wait
// for. It fades in and out, so the stop isn't a bare freeze.
namespace {
    // One UTF-8 character from p_At: its end.
    size_t NextChar(const std::string& p_Text, size_t p_At) {
        size_t s_End = p_At + 1;

        while (s_End < p_Text.size() && (static_cast<unsigned char>(p_Text[s_End]) & 0xC0) == 0x80)
            ++s_End;

        return s_End;
    }

    float SpacedWidth(ImFont* p_Font, float p_Size, const std::string& p_Text, float p_Spacing) {
        float s_Width = 0.f;
        int s_Chars = 0;

        for (size_t i = 0; i < p_Text.size();) {
            const size_t j = NextChar(p_Text, i);
            s_Width += p_Font->CalcTextSizeA(p_Size, FLT_MAX, 0.f, p_Text.data() + i, p_Text.data() + j).x;
            ++s_Chars;
            i = j;
        }

        return s_Chars > 1 ? s_Width + p_Spacing * static_cast<float>(s_Chars - 1) : s_Width;
    }

    // Letters p_Spacing apart, centred on p_CentreX, a soft shadow under them.
    void SpacedText(ImDrawList* p_List, ImFont* p_Font, float p_Size, float p_CentreX, float p_Y, ImU32 p_Colour, const std::string& p_Text,
        float p_Spacing, int p_ShadowAlpha) {
        float s_X = p_CentreX - SpacedWidth(p_Font, p_Size, p_Text, p_Spacing) * 0.5f;
        const float s_Drop = std::max(1.f, p_Size * 0.04f);

        for (size_t i = 0; i < p_Text.size();) {
            const size_t j = NextChar(p_Text, i);
            const char* s_A = p_Text.data() + i;
            const char* s_B = p_Text.data() + j;

            if (p_ShadowAlpha > 0)
                p_List->AddText(p_Font, p_Size, ImVec2(s_X + s_Drop, p_Y + s_Drop), IM_COL32(0, 0, 0, p_ShadowAlpha), s_A, s_B);

            p_List->AddText(p_Font, p_Size, ImVec2(s_X, p_Y), p_Colour, s_A, s_B);
            s_X += p_Font->CalcTextSizeA(p_Size, FLT_MAX, 0.f, s_A, s_B).x + p_Spacing;
            i = j;
        }
    }

    float EaseOut(float t) {
        t = std::clamp(t, 0.f, 1.f);
        return 1.f - (1.f - t) * (1.f - t) * (1.f - t);
    }

    // HITMAN's red.
    constexpr int c_PauseR = 204, c_PauseG = 66, c_PauseB = 74;
    ImU32 PauseRed(float p_Alpha) { return IM_COL32(c_PauseR, c_PauseG, c_PauseB, static_cast<int>(std::clamp(p_Alpha, 0.f, 1.f) * 255.f)); }
}

void HitmanCoop::DrawPauseScreen(const coop::SessionStatus& p_Status) {
    bool s_Held, s_Waiting, s_OwnMenu;
    double s_For, s_Left, s_WaitLeft;

    {
        std::lock_guard s_Lock(m_StatusMutex);
        s_Held = m_OverlayPartnerHold;
        s_Waiting = m_OverlayWaiting;
        s_OwnMenu = m_OverlayOwnMenu;
        s_For = m_OverlayPauseFor;
        s_Left = m_OverlayPauseLeft;
        s_WaitLeft = m_OverlayWaitLeft;
    }

    const double s_Now = Now();
    const bool s_Preview = s_Now < m_PausePreviewUntil;

    if (s_Preview) {
        s_Held = true;
        s_Waiting = false;
        s_OwnMenu = false;
        s_For = s_Now - (m_PausePreviewUntil - 6.0);
        s_Left = 120.0 - s_For;
    }

    // Our own pause menu is on screen over it: the game's own then.
    const bool s_Want = (s_Held || s_Waiting) && !s_OwnMenu && (s_Preview || p_Status.state == coop::SessionState::Connected);
    const float s_Dt = std::clamp(ImGui::GetIO().DeltaTime, 0.f, 0.1f);

    // What it says, kept while it fades out.
    if (s_Want) {
        const int s_Menu = p_Status.peerStateKnown ? p_Status.peerState.menu : 0;
        const std::string s_Name = s_Preview || p_Status.peerName.empty() ? std::string("Your partner") : p_Status.peerName;
        m_PauseWaiting = !s_Held && s_Waiting;

        if (m_PauseWaiting) {
            m_PauseTitle = "Mission on hold";
            m_PauseLine = s_Name + " is still loading in";
            m_PauseFoot = "Starting without them in " + Clock(std::max(0.0, s_WaitLeft));
        }
        else {
            m_PauseTitle = "Game paused";
            m_PauseLine = s_Name + " is in " + (s_Menu > 0 ? MenuName(s_Menu) : "the pause menu");
            m_PauseFoot = "Paused " + Clock(std::max(0.0, s_For)) + ". It goes on when they close it" +
                (s_Left < 60.0 ? ", or in " + Clock(std::max(0.0, s_Left)) : std::string());
        }
    }

    // In over a third of a second, out over a quarter.
    m_PauseFx = std::clamp(m_PauseFx + (s_Want ? s_Dt / 0.35f : -s_Dt / 0.25f), 0.f, 1.f);

    if (m_PauseFx <= 0.f)
        return;

    const float s_Fx = EaseOut(m_PauseFx);
    const ImGuiViewport* s_View = ImGui::GetMainViewport();
    const ImVec2 s_Min = s_View->Pos;
    const ImVec2 s_Max(s_View->Pos.x + s_View->Size.x, s_View->Pos.y + s_View->Size.y);
    const float s_W = s_View->Size.x, s_H = s_View->Size.y;
    const float s_Scale = Kit::Body() / 20.f;
    ImDrawList* s_List = ImGui::GetBackgroundDrawList();

    // The game dimmed, a little more towards the middle band where the card sits.
    s_List->AddRectFilled(s_Min, s_Max, IM_COL32(12, 13, 16, static_cast<int>(135.f * s_Fx)));
    const float s_BandTop = s_Min.y + s_H * 0.30f, s_BandBottom = s_Min.y + s_H * 0.64f, s_BandMid = (s_BandTop + s_BandBottom) * 0.5f;
    const ImU32 s_Clear = IM_COL32(0, 0, 0, 0), s_Band = IM_COL32(0, 0, 0, static_cast<int>(120.f * s_Fx));
    s_List->AddRectFilledMultiColor(ImVec2(s_Min.x, s_BandTop), ImVec2(s_Max.x, s_BandMid), s_Clear, s_Clear, s_Band, s_Band);
    s_List->AddRectFilledMultiColor(ImVec2(s_Min.x, s_BandMid), ImVec2(s_Max.x, s_BandBottom), s_Band, s_Band, s_Clear, s_Clear);

    // The red border: a glow from each edge inwards, breathing slowly, and a hairline on the edge.
    const float s_Breath = 0.88f + 0.12f * std::sin(static_cast<float>(s_Now) * 2.2f);
    const float s_Edge = 0.16f * s_Fx * s_Breath;
    const float s_Depth = std::min(s_W, s_H) * 0.14f;
    const ImU32 s_Red = PauseRed(s_Edge), s_Fade = PauseRed(0.f);
    s_List->AddRectFilledMultiColor(s_Min, ImVec2(s_Max.x, s_Min.y + s_Depth), s_Red, s_Red, s_Fade, s_Fade);
    s_List->AddRectFilledMultiColor(ImVec2(s_Min.x, s_Max.y - s_Depth), s_Max, s_Fade, s_Fade, s_Red, s_Red);
    s_List->AddRectFilledMultiColor(s_Min, ImVec2(s_Min.x + s_Depth, s_Max.y), s_Red, s_Fade, s_Fade, s_Red);
    s_List->AddRectFilledMultiColor(ImVec2(s_Max.x - s_Depth, s_Min.y), s_Max, s_Fade, s_Red, s_Red, s_Fade);
    // (a tighter, stronger glow right at the edge)
    const float s_Tight = s_Depth * 0.18f;
    const ImU32 s_Hot = PauseRed(0.18f * s_Fx);
    s_List->AddRectFilledMultiColor(s_Min, ImVec2(s_Max.x, s_Min.y + s_Tight), s_Hot, s_Hot, s_Fade, s_Fade);
    s_List->AddRectFilledMultiColor(ImVec2(s_Min.x, s_Max.y - s_Tight), s_Max, s_Fade, s_Fade, s_Hot, s_Hot);
    s_List->AddRectFilledMultiColor(s_Min, ImVec2(s_Min.x + s_Tight, s_Max.y), s_Hot, s_Fade, s_Fade, s_Hot);
    s_List->AddRectFilledMultiColor(ImVec2(s_Max.x - s_Tight, s_Min.y), s_Max, s_Fade, s_Hot, s_Hot, s_Fade);
    s_List->AddRect(ImVec2(s_Min.x + 1.f, s_Min.y + 1.f), ImVec2(s_Max.x - 1.f, s_Max.y - 1.f), PauseRed(0.45f * s_Fx), 0.f, 0, 2.f);

    // The card, rising a little into place as it appears.
    ImFont* s_Black = SDK()->GetImGuiBlackFont();
    ImFont* s_Bold = SDK()->GetImGuiBoldFont();
    ImFont* s_Regular = SDK()->GetImGuiRegularFont();

    if (!s_Black || !s_Bold || !s_Regular)
        s_Black = s_Bold = s_Regular = ImGui::GetFont();

    const float s_Cx = s_Min.x + s_W * 0.5f;
    float s_Y = s_Min.y + s_H * 0.36f + (1.f - s_Fx) * 18.f * s_Scale;
    const int s_TextAlpha = static_cast<int>(255.f * s_Fx);
    const int s_Shadow = static_cast<int>(150.f * s_Fx);

    // "Co-op" over it, small and red, with the pause mark (or the hourglass's sand) beside it.
    const float s_TagSize = 19.f * s_Scale;
    const std::string s_Tag = "Co-op";
    const float s_TagSpacing = 0.f;
    const float s_TagWidth = SpacedWidth(s_Bold, s_TagSize, s_Tag, s_TagSpacing);
    SpacedText(s_List, s_Bold, s_TagSize, s_Cx, s_Y, PauseRed(s_Fx), s_Tag, s_TagSpacing, s_Shadow);
    {
        const float s_BarH = s_TagSize * 0.9f, s_BarW = s_TagSize * 0.22f;
        const float s_X = s_Cx - s_TagWidth * 0.5f - s_TagSize * 1.1f;

        if (m_PauseWaiting) {
            const float s_Spin = static_cast<float>(std::fmod(s_Now, 1.2) / 1.2);
            s_List->AddCircle(ImVec2(s_X + s_BarW, s_Y + s_TagSize * 0.52f), s_BarH * 0.45f, PauseRed(0.35f * s_Fx), 24, 2.f * s_Scale);
            s_List->PathArcTo(ImVec2(s_X + s_BarW, s_Y + s_TagSize * 0.52f), s_BarH * 0.45f, s_Spin * 6.2832f, s_Spin * 6.2832f + 1.6f, 12);
            s_List->PathStroke(PauseRed(s_Fx), 0, 2.f * s_Scale);
        }
        else {
            s_List->AddRectFilled(ImVec2(s_X, s_Y + s_TagSize * 0.08f), ImVec2(s_X + s_BarW, s_Y + s_TagSize * 0.08f + s_BarH), PauseRed(s_Fx));
            s_List->AddRectFilled(ImVec2(s_X + s_BarW * 1.9f, s_Y + s_TagSize * 0.08f), ImVec2(s_X + s_BarW * 2.9f, s_Y + s_TagSize * 0.08f + s_BarH),
                PauseRed(s_Fx));
        }
    }

    s_Y += s_TagSize * 1.7f;

    // The title: heavy capitals, their spacing closing in as it appears.
    const float s_TitleSize = 62.f * s_Scale;
    const float s_TitleSpacing = s_TitleSize * 0.06f * (1.f - s_Fx);
    const float s_TitleWidth = SpacedWidth(s_Black, s_TitleSize, m_PauseTitle, s_TitleSpacing);
    SpacedText(s_List, s_Black, s_TitleSize, s_Cx, s_Y, IM_COL32(255, 255, 255, s_TextAlpha), m_PauseTitle, s_TitleSpacing, s_Shadow);
    s_Y += s_TitleSize * 1.12f;

    // The red rule under it, drawn out from the middle, fading at its ends.
    {
        const float s_Half = std::max(s_TitleWidth * 0.5f, 220.f * s_Scale) * s_Fx;
        const float s_Th = 3.f * s_Scale;
        const ImU32 s_Solid = PauseRed(s_Fx);
        s_List->AddRectFilledMultiColor(ImVec2(s_Cx - s_Half, s_Y), ImVec2(s_Cx, s_Y + s_Th), s_Fade, s_Solid, s_Solid, s_Fade);
        s_List->AddRectFilledMultiColor(ImVec2(s_Cx, s_Y), ImVec2(s_Cx + s_Half, s_Y + s_Th), s_Solid, s_Fade, s_Fade, s_Solid);
    }

    s_Y += 22.f * s_Scale;

    // Who, and where they are.
    const float s_LineSize = 25.f * s_Scale;
    SpacedText(s_List, s_Bold, s_LineSize, s_Cx, s_Y, IM_COL32(235, 235, 235, s_TextAlpha), m_PauseLine, 0.f, s_Shadow);
    s_Y += s_LineSize * 1.9f;

    // The time, quietly.
    const float s_FootSize = 17.f * s_Scale;
    SpacedText(s_List, s_Regular, s_FootSize, s_Cx, s_Y, IM_COL32(205, 208, 214, static_cast<int>(235.f * s_Fx)), m_PauseFoot, 0.f,
        s_Shadow);
}

// What the partner is up to, in a corner of the screen.
void HitmanCoop::DrawHud(const coop::SessionStatus& p_Status, bool p_InMission, const SdkWorld::Overlay& p_Overlay, bool p_Reconnecting) {
    const ImGuiViewport* s_View = ImGui::GetMainViewport();
    const bool s_Left = m_HudCorner == 1 || m_HudCorner == 3;
    const bool s_Bottom = m_HudCorner >= 2;
    // Below the corner (where arrows to marks off the top of the screen go), or above the bottom one.
    m_HudBottom = s_Bottom ? s_View->Pos.y + s_View->Size.y - 140.f : s_View->Pos.y + (s_View->Size.y < 800.f ? 60.f : 96.f);

    if (!m_ShowHud || m_HideOverlay || (p_Status.role == coop::SessionRole::None && !p_Reconnecting))
        return;

    coop::MsgPlayerState s_Ours;
    bool s_Waiting;
    double s_WaitLeft, s_Together, s_Still;
    int s_Ready;

    {
        std::lock_guard s_Lock(m_StatusMutex);
        s_Ours = m_OverlayOurs;
        s_Waiting = m_OverlayWaiting;
        s_WaitLeft = m_OverlayWaitLeft;
        s_Together = m_OverlayTogether;
        s_Ready = m_OverlayReady;
        s_Still = m_OverlayPartnerStill;
    }

    const Palette s_Palette = Colours(m_ColourBlind);
    const bool s_Connected = p_Status.state == coop::SessionState::Connected;
    const std::string s_Name = p_Status.peerName.empty() ? std::string("Partner") : p_Status.peerName;

    // The lines under the name: only what there is to say. Each with its icon and colour.
    struct Said {
        ImVec4 colour;
        const char* icon;
        std::string text;
    };
    std::vector<Said> s_Lines;
    const auto Say = [&](const ImVec4& p_Colour, const char* p_Icon, const std::string& p_Text) { s_Lines.push_back({ p_Colour, p_Icon, p_Text }); };

    if (!s_Connected)
        Say(p_Reconnecting ? Kit::c_Gold : Kit::c_Muted, p_Reconnecting ? ICON_MD_REFRESH : ICON_MD_HOURGLASS_EMPTY, p_Reconnecting ? std::string("Reconnecting...") :
            p_Status.state == coop::SessionState::Listening ? std::string("Waiting for a friend") : p_Status.state == coop::SessionState::Connecting ? std::string("Connecting...") :
            std::string("Not connected"));
    else {
        const auto& s_Theirs = p_Status.peerState;
        const int s_Menu = p_Status.peerStateKnown ? s_Theirs.menu : 0;

        if (s_Waiting)
            Say(Kit::c_Gold, ICON_MD_HOURGLASS_EMPTY, "Loading in, starting in " + Clock(s_WaitLeft) + " at the latest");

        if (s_Ready == 2)
            Say(Kit::c_Gold, ICON_MD_HOW_TO_REG, "Asks if you're ready (" + Hotkeys::Words(Hotkeys::Action::ReadyCheck) + ")");
        else if (s_Ready == 1)
            Say(Kit::c_Muted, ICON_MD_HOW_TO_REG, "Asked if they're ready...");

        char s_Text[96];

        if (p_Status.peerSilence > 2.5 && !p_Status.peerBusy) {
            std::snprintf(s_Text, sizeof(s_Text), "No word for %.0f s", p_Status.peerSilence);
            Say(s_Palette.bad, ICON_MD_WARNING, s_Text);
        }
        else if (p_Status.peerBusy)
            Say(Kit::c_Gold, ICON_MD_HOURGLASS_EMPTY, std::string("Is ") + coop::LoadStageName(p_Status.peerBusyStage));
        else if (p_Status.peerPaused || s_Menu > 0)
            Say(Kit::c_Gold, ICON_MD_PAUSE, std::string("In ") + (s_Menu > 0 ? MenuName(s_Menu) : "the pause menu") + (p_Status.peerPaused && !m_PauseTogether ? " (yours keeps running)" : ""));
        else if (p_Status.peerStateKnown && (s_Theirs.flags & coop::PlayerFlag_Away)) {
            // (In split-screen only one of the two windows is ever in front.)
            if (!m_SplitScreen)
                Say(Kit::c_Gold, ICON_MD_DESKTOP_WINDOWS, "Tabbed out of the game");
        }
        else if (p_Status.synced && s_Still > 120.0)
            Say(Kit::c_Muted, ICON_MD_ACCESSIBILITY, "Hasn't moved for " + Clock(s_Still));
        else if (!p_Status.synced)
            Say(Kit::c_Muted, ICON_MD_INFO, p_InMission ? "Not in the same mission yet" : "In the menus");

        if (p_Status.synced && p_Status.peerStateKnown) {
            const bool s_Trespassing = (s_Theirs.flags & coop::PlayerFlag_Trespassing) != 0;
            const int s_Threat = std::min<int>(s_Theirs.threat, coop::Threat_Count - 1);

            if (s_Threat > 0 || s_Trespassing) {
                std::string s_What = s_Threat > 0 ? c_ThreatNames[s_Threat] : "trespassing";
                s_What[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(s_What[0])));

                if (s_Threat > 0 && s_Trespassing)
                    s_What += ", trespassing";

                Say(s_Threat >= coop::Threat_Hunted ? s_Palette.bad : Kit::c_Gold, ICON_MD_VISIBILITY, s_What);
            }

            if (!p_Overlay.partnerDisguise.empty() && p_Overlay.partnerDisguise != "their suit")
                Say(Kit::c_Muted, ICON_MD_CHECKROOM, p_Overlay.partnerDisguise);

            // The team's Silent Assassin, as both games' events have it so far.
            const std::string s_Broken = coop::GameEvents::SilentAssassinBroken(s_Ours, s_Theirs);
            Say(s_Broken.empty() ? s_Palette.good : Kit::c_Muted, s_Broken.empty() ? ICON_MD_STAR : ICON_MD_STAR_BORDER,
                s_Broken.empty() ? std::string("Silent Assassin") : "Silent Assassin lost: " + s_Broken);
        }

        if (p_Status.congested)
            Say(s_Palette.bad, ICON_MD_WARNING, "The connection is struggling");
    }

    // The first line: their name, how far they are, how long you've been in together. The connection only when it
    // isn't good.
    std::vector<std::pair<std::string, ImVec4>> s_Facts;

    if (s_Connected) {
        if (p_Status.synced && p_Overlay.partnerShown)
            s_Facts.push_back({ m_World.Distance(p_Overlay.partnerDistance), Kit::c_Paper });

        if (s_Together >= 0.0)
            s_Facts.push_back({ Clock(s_Together), Kit::c_Muted });

        char s_Text[48];

        if (p_Status.stats.pingMs >= 80.f || p_Status.stats.lossPercent >= 2.f) {
            std::snprintf(s_Text, sizeof(s_Text), p_Status.stats.lossPercent >= 2.f ? "%.0f ms, %.0f%% lost" : "%.0f ms", p_Status.stats.pingMs, p_Status.stats.lossPercent);
            s_Facts.push_back({ s_Text, p_Status.stats.pingMs >= 160.f || p_Status.stats.lossPercent >= 8.f ? s_Palette.bad : Kit::c_Gold });
        }
    }

    const size_t s_Unread = s_Connected ? m_World.PartnerChatCount() - std::min(m_ChatSeen, m_World.PartnerChatCount()) : 0;

    Kit::SetScale(m_HudScale);
    const float s_Pad = Kit::S(12.f), s_RowH = Kit::FontPx(0.92f) * 1.55f, s_FirstH = Kit::FontPx(1.f) * 1.45f, s_IconW = Kit::S(21.f), s_Between = Kit::S(12.f);
    const std::string s_Head = s_Connected ? s_Name : std::string("Co-op");
    const float s_Most = std::min(s_View->Size.x * 0.32f, Kit::S(360.f));
    float s_FirstW = std::min(Kit::TextWidth(Kit::Weight::Bold, 1.f, s_Head.c_str()), Kit::S(170.f));

    for (const auto& s_Fact : s_Facts)
        s_FirstW += s_Between + Kit::TextWidth(Kit::Weight::Medium, 0.9f, s_Fact.first.c_str());

    const std::string s_New = std::to_string(s_Unread);

    if (s_Unread > 0)
        s_FirstW += s_Between + s_IconW + Kit::TextWidth(Kit::Weight::Medium, 0.9f, s_New.c_str());

    float s_W = s_FirstW;

    for (const Said& s_Line : s_Lines)
        s_W = std::max(s_W, s_IconW + Kit::TextWidth(Kit::Weight::Medium, 0.92f, s_Line.text.c_str()));

    s_W = std::min(s_W, s_Most) + s_Pad * 2.f;
    const float s_H = s_Pad * 1.7f + s_FirstH + s_RowH * static_cast<float>(s_Lines.size());
    const ImVec2 s_Min(s_Left ? s_View->Pos.x + 20.f : s_View->Pos.x + s_View->Size.x - 20.f - s_W, s_Bottom ? m_HudBottom - s_H : m_HudBottom);
    ImDrawList* s_List = ImGui::GetBackgroundDrawList();
    // (The setting counts for more at its low end: words over a bright wall need something behind them.)
    s_List->AddRectFilled(s_Min, ImVec2(s_Min.x + s_W, s_Min.y + s_H), Kit::Col(Kit::c_Back, m_HudOpacity > 0.f ? std::pow(m_HudOpacity, 0.55f) : 0.f), Kit::S(10.f));

    float s_X = s_Min.x + s_Pad, s_Y = s_Min.y + s_Pad * 0.85f;
    const float s_NameW = std::min(Kit::TextWidth(Kit::Weight::Bold, 1.f, s_Head.c_str()), Kit::S(170.f));
    Kit::Line(s_List, Kit::Weight::Bold, 1.f, ImVec2(s_X, s_Y + (s_FirstH - Kit::FontPx(1.f)) * 0.5f), Kit::Col(s_Connected ? Kit::c_Partner : Kit::c_Paper), s_Head, s_NameW + 1.f);
    s_X += s_NameW;

    for (const auto& s_Fact : s_Facts) {
        s_X += s_Between;
        Kit::Line(s_List, Kit::Weight::Medium, 0.9f, ImVec2(s_X, s_Y + (s_FirstH - Kit::FontPx(0.9f)) * 0.5f), Kit::Col(s_Fact.second), s_Fact.first);
        s_X += Kit::TextWidth(Kit::Weight::Medium, 0.9f, s_Fact.first.c_str());
    }

    const auto Icon = [&](float p_X, float p_MidY, const ImVec4& p_Colour, const char* p_Icon) {
        const float s_Px = Kit::FontPx(0.98f);
        s_List->AddText(Kit::Font(Kit::Weight::Regular), s_Px, ImVec2(p_X, p_MidY - s_Px * 0.5f), Kit::Col(p_Colour), p_Icon);
    };

    if (s_Unread > 0) {
        s_X += s_Between;
        Icon(s_X, s_Y + s_FirstH * 0.5f, Kit::c_Chat, ICON_MD_CHAT);
        Kit::Line(s_List, Kit::Weight::Medium, 0.9f, ImVec2(s_X + s_IconW, s_Y + (s_FirstH - Kit::FontPx(0.9f)) * 0.5f), Kit::Col(Kit::c_Chat), s_New);
    }

    s_Y += s_FirstH;

    for (const Said& s_Line : s_Lines) {
        Icon(s_Min.x + s_Pad, s_Y + s_RowH * 0.5f, s_Line.colour, s_Line.icon);
        Kit::Line(s_List, Kit::Weight::Medium, 0.92f, ImVec2(s_Min.x + s_Pad + s_IconW, s_Y + (s_RowH - Kit::FontPx(0.92f)) * 0.5f), Kit::Col(s_Line.colour), s_Line.text,
            s_W - s_Pad * 2.f - s_IconW + 1.f);
        s_Y += s_RowH;
    }

    Kit::SetScale(1.f);
    m_HudBottom = s_Bottom ? s_Min.y : s_Min.y + s_H;
}

void HitmanCoop::DrawToasts() {
    if (!m_ShowToasts || m_HideOverlay)
        return;

    const auto s_Toasts = m_World.CopyToasts();
    const double s_Now = Now();
    const double s_Seconds = m_ToastSeconds;

    // Longer messages stay longer (a second for every 40 letters, up to 6 more).
    const auto Life = [&](const SdkWorld::Toast& t) { return s_Seconds + std::min(6.0, static_cast<double>(t.text.size()) / 40.0); };
    std::vector<size_t> s_Alive;

    for (size_t i = 0; i < s_Toasts.size(); ++i)
        if (s_Now - s_Toasts[i].time < Life(s_Toasts[i]))
            s_Alive.push_back(i);

    // At most four at once, the newest: a burst (a few kills, a restart) doesn't fill the screen. Three in half a screen.
    const ImGuiViewport* s_View = ImGui::GetMainViewport();
    const size_t s_Most = s_View->Size.y < 800.f ? 3 : 4;

    if (s_Alive.size() > s_Most)
        s_Alive.erase(s_Alive.begin(), s_Alive.end() - static_cast<std::ptrdiff_t>(s_Most));

    if (s_Alive.empty())
        return;

    // Cards under the game's objectives list (top left), or top right when the HUD is there: a dark card with an
    // icon in the colour of what it is about, sliding in and fading out the way the game's own notices do.
    Kit::SetScale(m_HudScale);
    const bool s_Right = m_HudCorner == 1;
    const float s_Width = std::min(s_View->Size.x * 0.30f, Kit::S(340.f)), s_Pad = Kit::S(12.f), s_IconW = Kit::S(26.f), s_Size = Kit::FontPx(0.94f), s_LineH = s_Size * 1.32f;
    const Palette s_Palette = Colours(m_ColourBlind);
    // (Behind the co-op menu while it is open.)
    ImDrawList* s_List = m_ShowWindow && m_OverlayOpen ? ImGui::GetBackgroundDrawList() : ImGui::GetForegroundDrawList();
    ImFont* s_Font = Kit::Font(Kit::Weight::Medium);
    float s_Y = s_View->Pos.y + (s_View->Size.y < 800.f ? 136.f : 160.f);

    for (const size_t s_Index : s_Alive) {
        const auto& s_Toast = s_Toasts[s_Index];
        const double s_Age = s_Now - s_Toast.time;
        const double s_Left = Life(s_Toast) - s_Age;
        const ImVec4 s_Accent = s_Toast.kind == SdkWorld::ToastKind::Warning ? s_Palette.bad : s_Toast.kind == SdkWorld::ToastKind::Partner ? Kit::c_Partner :
            s_Toast.kind == SdkWorld::ToastKind::Chat ? Kit::c_Chat : Kit::c_Muted;
        const char* s_Icon = s_Toast.kind == SdkWorld::ToastKind::Warning ? ICON_MD_WARNING : s_Toast.kind == SdkWorld::ToastKind::Partner ? ICON_MD_PERSON :
            s_Toast.kind == SdkWorld::ToastKind::Chat ? ICON_MD_CHAT : ICON_MD_INFO;
        std::string s_Text = s_Toast.text;

        if (s_Toast.count > 1)
            s_Text += "  x" + std::to_string(s_Toast.count);

        // In over 0.2 s, out over the last second.
        const float s_In = static_cast<float>(std::clamp(s_Age / 0.2, 0.0, 1.0));
        const float s_Alpha = static_cast<float>(std::clamp(s_Left, 0.0, 1.0)) * s_In;
        const float s_Slide = (1.f - s_In) * (1.f - s_In) * Kit::S(36.f) * (s_Right ? 1.f : -1.f);
        const std::vector<std::string> s_Lines = Kit::Wrap(s_Font, s_Size, s_Text, s_Width - s_Pad * 2.f - s_IconW);
        float s_TextW = 0.f;

        for (const auto& s_Line : s_Lines)
            s_TextW = std::max(s_TextW, s_Font->CalcTextSizeA(s_Size, FLT_MAX, 0.f, s_Line.c_str()).x);

        const float s_W = s_TextW + s_Pad * 2.f + s_IconW;
        const float s_H = s_Pad * 1.5f + s_LineH * static_cast<float>(s_Lines.size());
        const float s_X = (s_Right ? s_View->Pos.x + s_View->Size.x - 20.f - s_W : s_View->Pos.x + 20.f) + s_Slide;
        s_List->AddRectFilled(ImVec2(s_X, s_Y), ImVec2(s_X + s_W, s_Y + s_H), Kit::Col(Kit::c_Back, 0.86f * s_Alpha), Kit::S(9.f));
        const float s_IconPx = Kit::FontPx(1.08f);
        s_List->AddText(Kit::Font(Kit::Weight::Regular), s_IconPx, ImVec2(s_X + s_Pad, s_Y + s_Pad * 0.75f + s_LineH * 0.5f - s_IconPx * 0.5f), Kit::Col(s_Accent, s_Alpha), s_Icon);

        for (size_t l = 0; l < s_Lines.size(); ++l)
            s_List->AddText(s_Font, s_Size, ImVec2(std::floor(s_X + s_Pad + s_IconW), std::floor(s_Y + s_Pad * 0.75f + s_LineH * static_cast<float>(l) + (s_LineH - s_Size) * 0.5f)),
                Kit::Col(Kit::c_Paper, s_Alpha), s_Lines[l].c_str());

        s_Y += s_H + Kit::S(6.f);

        if (s_Y > s_View->Pos.y + s_View->Size.y * 0.75f)
            break;
    }

    Kit::SetScale(1.f);
}

// ---- The co-op menu -----------------------------------------------------------------------------
// One window: a bar at the top (pages, where things stand), the page under it. Home has what a session needs and,
// beside it, the settings that matter while playing; everything else is under Settings. (Rebuilt in sync fix 28.)

namespace {
    // A page's cards beside each other: this many points between them.
    constexpr float c_Between = 14.f;

    std::string PageOf(int p_Page) {
        static constexpr const char* c_Names[] = { "Home", "Chat", "Mission", "Settings", "Keys", "Help" };
        return c_Names[std::clamp(p_Page, 0, 5)];
    }
}

void HitmanCoop::OnDrawMenu() {
    if (ImGui::Button(ICON_MD_PEOPLE " CO-OP"))
        m_ShowWindow = !m_ShowWindow;
}

// Where things stand, for the top bar: a colour and a few words.
void HitmanCoop::StatusLine(const coop::SessionStatus& p_Status, bool p_InMission, ImVec4& p_Colour, std::string& p_Text) const {
    const Palette s_Palette = Colours(m_ColourBlind);
    p_Colour = Kit::c_Faint;
    p_Text = "Not in a session";

    if (p_Status.state == coop::SessionState::Listening) {
        p_Colour = Kit::c_Gold;
        p_Text = "Waiting for your partner";
    }
    else if (p_Status.state == coop::SessionState::Connecting) {
        p_Colour = Kit::c_Gold;
        p_Text = "Connecting...";
    }
    else if (p_Status.state == coop::SessionState::Failed) {
        p_Colour = s_Palette.bad;
        p_Text = "Disconnected";
    }
    else if (p_Status.state == coop::SessionState::Connected) {
        p_Colour = p_Status.synced ? s_Palette.good : Kit::c_Gold;
        p_Text = "With " + p_Status.peerName + (p_Status.synced ? "" : p_InMission ? ", other mission" : ", in the menus");
    }
}

// What must be seen on every page: co-op being off, versions that don't match.
void HitmanCoop::DrawHeader(const coop::SessionStatus& p_Status) {
    const auto Note = [&](const char* p_Id, const ImVec4& p_Colour, const std::string& p_Text) {
        Kit::BeginCard(p_Id, 0.f, 0.f, &p_Colour);
        Kit::Text("%s", p_Text.c_str());
        Kit::EndCard();
        Kit::Gap(c_Between);
    };

    if (!m_Unsupported.empty())
        Note("##Off", Kit::c_Bad, !m_WrongGame.empty() ? m_WrongGame :
            "This game version (" + m_GameVersion + ") doesn't work with HITMAN Co-op " + c_ModVersion + ": the mod loader couldn't find " + m_Unsupported +
            " in it. Co-op stays off so nothing can break. Update the game, then get the HITMAN Co-op build made for it.");

    if (p_Status.state != coop::SessionState::Connected)
        return;

    if (!p_Status.peerModVersion.empty() && p_Status.peerModVersion != c_ModVersion)
        Note("##Versions", Kit::c_Warn, p_Status.peerName + " has HITMAN Co-op " + p_Status.peerModVersion + ", you have " + c_ModVersion + ". Both of you need the same version.");

    if (!p_Status.peerGameVersion.empty() && p_Status.peerGameVersion != m_GameVersion)
        Note("##Games", Kit::c_Warn, "Different game versions (" + m_GameVersion + " here, " + p_Status.peerGameVersion + " there). Update both games so everyone in the mission stays in step.");
}

void HitmanCoop::DrawSteamFriends(bool p_Hosting) {
    Kit::Heading(p_Hosting ? "Invite a Steam friend" : "Steam friends");

    if (!SteamLink::Available()) {
        Kit::Caption("Steam invites need the Steam version of HITMAN, signed in to Steam (%s).", SteamLink::Describe().c_str());
        return;
    }

    const std::vector<SteamLink::Friend> s_Friends = SteamLink::Friends();

    if (s_Friends.empty()) {
        Kit::Caption("None of your Steam friends are online right now.");
        return;
    }

    const float s_RowH = Kit::S(44.f);
    const int s_Shown = static_cast<int>(std::min<size_t>(s_Friends.size(), 40));
    const float s_ListH = static_cast<float>(std::min(s_Shown, 4)) * s_RowH;
    ImGui::BeginChild("##Friends", ImVec2(0.f, s_ListH), ImGuiChildFlags_None);
    const float s_W = ImGui::GetContentRegionAvail().x;

    for (int i = 0; i < s_Shown; ++i) {
        const SteamLink::Friend& s_Friend = s_Friends[i];
        ImGui::PushID(static_cast<int>(s_Friend.id & 0x7FFFFFFF));
        const ImVec2 s_Row = ImGui::GetCursorScreenPos();
        ImDrawList* s_List = ImGui::GetWindowDrawList();
        const float s_BtnW = Kit::S(92.f);

        if (i > 0)
            s_List->AddLine(s_Row, ImVec2(s_Row.x + s_W, s_Row.y), Kit::Col(Kit::c_Line));

        s_List->AddCircleFilled(ImVec2(s_Row.x + Kit::S(6.f), s_Row.y + s_RowH * 0.5f), Kit::S(4.f),
            Kit::Col(s_Friend.hosting ? Kit::c_RedHi : s_Friend.inHitman ? Colours(m_ColourBlind).good : Kit::c_Faint), 16);
        const float s_X = s_Row.x + Kit::S(22.f), s_Room = s_W - Kit::S(34.f) - s_BtnW;
        Kit::Line(s_List, Kit::Weight::Medium, 0.97f, ImVec2(s_X, s_Row.y + s_RowH * 0.5f - Kit::FontPx(0.97f) - Kit::S(0.5f)), Kit::Col(Kit::c_Paper), s_Friend.name, s_Room);
        const char* s_What = s_Friend.hosting ? "Hosting co-op now" : s_Friend.inHitman ? (s_Friend.played ? "Playing HITMAN, played with you before" : "Playing HITMAN") :
            s_Friend.played ? "Online, played with you before" : "Online";
        Kit::Line(s_List, Kit::Weight::Regular, 0.84f, ImVec2(s_X, s_Row.y + s_RowH * 0.5f + Kit::S(2.f)), Kit::Col(Kit::c_Muted), s_What, s_Room);
        ImGui::SetCursorScreenPos(ImVec2(s_Row.x + s_W - s_BtnW, s_Row.y + Kit::S(7.f)));

        if (s_Friend.hosting && !p_Hosting) {
            if (Kit::Button("Join", Kit::Style::Primary, s_BtnW, s_RowH - Kit::S(14.f))) {
                SaveSettings();
                PushCommand({ Command::Kind::Join, SteamLink::Address(s_Friend.id), 0, m_NameBuffer, m_RelayBuffer });
            }
        }
        else if (Kit::Button("Invite", Kit::Style::Secondary, s_BtnW, s_RowH - Kit::S(14.f))) {
            if (p_Hosting)
                SteamLink::Invite(s_Friend.id);
            else {
                // Host first; the invite goes out once hosting (see DrawSession).
                m_PendingInvite = s_Friend.id;
                SaveSettings();
                PushCommand({ Command::Kind::Host, {}, static_cast<uint16_t>(m_Port), m_NameBuffer, m_RelayBuffer });
            }
        }

        ImGui::SetCursorScreenPos(ImVec2(s_Row.x, s_Row.y + s_RowH));
        ImGui::Dummy(ImVec2(0.f, 0.f));
        ImGui::SetCursorScreenPos(ImVec2(s_Row.x, s_Row.y + s_RowH));
        ImGui::PopID();
    }

    ImGui::EndChild();

    if (SteamLink::OverlayEnabled() && Kit::Button(ICON_MD_GROUP_ADD " Open Steam's invite window", Kit::Style::Ghost)) {
        if (p_Hosting)
            SteamLink::OpenInviteWindow();
        else {
            m_PendingOverlayInvite = true;
            SaveSettings();
            PushCommand({ Command::Kind::Host, {}, static_cast<uint16_t>(m_Port), m_NameBuffer, m_RelayBuffer });
        }
    }
}

void HitmanCoop::DrawJoinBox() {
    const float s_H = Kit::S(36.f), s_JoinW = Kit::S(84.f), s_PasteW = Kit::S(40.f), s_Space = ImGui::GetStyle().ItemSpacing.x;
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - s_JoinW - s_PasteW - s_Space * 2.f);

    if (m_FocusJoin) {
        ImGui::SetKeyboardFocusHere();
        m_FocusJoin = false;
    }

    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(Kit::S(11.f), std::floor((s_H - ImGui::GetFontSize()) * 0.5f)));
    const bool s_Enter = ImGui::InputTextWithHint("##Address", "Join code or address", m_AddressBuffer, sizeof(m_AddressBuffer),
        ImGuiInputTextFlags_EnterReturnsTrue | (m_Streamer ? ImGuiInputTextFlags_Password : 0));
    ImGui::PopStyleVar();
    ImGui::SameLine();

    if (Kit::Button(ICON_MD_CONTENT_PASTE "##paste", Kit::Style::Secondary, s_PasteW, s_H)) {
        // The code from a chat message, without its spaces.
        if (const char* s_Clip = ImGui::GetClipboardText()) {
            std::string s_Clean;

            for (const char* c = s_Clip; *c && s_Clean.size() + 1 < sizeof(m_AddressBuffer); ++c)
                if (static_cast<unsigned char>(*c) > 0x20)
                    s_Clean += *c;

            strncpy_s(m_AddressBuffer, s_Clean.c_str(), _TRUNCATE);
        }
    }

    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Paste");

    ImGui::SameLine();

    if ((Kit::Button("Join##code", Kit::Style::Secondary, s_JoinW, s_H, m_AddressBuffer[0] != '\0') || s_Enter) && m_AddressBuffer[0] != '\0') {
        RememberJoin(m_AddressBuffer);
        SaveSettings();
        PushCommand({ Command::Kind::Join, m_AddressBuffer, 0, m_NameBuffer, m_RelayBuffer });
    }

    if (!m_RecentJoins.empty()) {
        const float s_Right = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;

        for (size_t i = 0; i < m_RecentJoins.size(); ++i) {
            const std::string s_Label = (m_Streamer ? "Recent #" + std::to_string(i + 1) : SteamLink::ParseAddress(m_RecentJoins[i], m_ScratchId) ?
                SteamLink::NameOf(m_ScratchId) : m_RecentJoins[i]) + "##recent" + std::to_string(i);

            if (i > 0 && ImGui::GetItemRectMax().x + Kit::S(120.f) < s_Right)
                ImGui::SameLine();

            if (Kit::Button(s_Label.c_str(), Kit::Style::Ghost, 0.f, Kit::S(28.f)))
                strncpy_s(m_AddressBuffer, m_RecentJoins[i].c_str(), _TRUNCATE);
        }
    }
}

// Home's left side: getting together, and once you are, your partner and the teamwork buttons.
void HitmanCoop::DrawSession(const coop::SessionStatus& p_Status, bool p_InMission, const std::optional<coop::RelayState>& p_Relay, float p_Width) {
    const Palette s_Palette = Colours(m_ColourBlind);
    const bool s_Hosting = p_Status.role == coop::SessionRole::Host;

    // An invite asked for before hosting: sent now that we host.
    if (s_Hosting && SteamLink::Available()) {
        if (m_PendingInvite) {
            SteamLink::Invite(m_PendingInvite);
            m_PendingInvite = 0;
        }

        if (m_PendingOverlayInvite) {
            SteamLink::OpenInviteWindow();
            m_PendingOverlayInvite = false;
        }
    }

    if (p_Status.role == coop::SessionRole::None) {
        if (p_Status.state == coop::SessionState::Failed && !p_Status.message.empty()) {
            Kit::BeginCard("##Failed", p_Width, 0.f, &s_Palette.bad);
            Kit::Heading("The session ended");
            Kit::Text("%s", p_Status.message.c_str());
            bool s_CanReconnect;
            {
                std::lock_guard s_Lock(m_StatusMutex);
                s_CanReconnect = m_OverlayCanReconnect;
            }

            if (s_CanReconnect && Kit::Button(ICON_MD_REFRESH " Reconnect", Kit::Style::Primary))
                PushCommand({ Command::Kind::Reconnect });

            Kit::EndCard();
            Kit::Gap(c_Between);
        }

        Kit::BeginCard("##Start", p_Width);
        const float s_TileW = std::floor((ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) * 0.5f);
        const ImVec2 s_Tile(s_TileW, Kit::S(74.f));

        if (Kit::Tile("host", ICON_MD_WIFI_TETHERING, "Host", SteamLink::Available() ? "Invite a friend" : "Get a join code", s_Tile, true, m_Unsupported.empty())) {
            SaveSettings();
            PushCommand({ Command::Kind::Host, {}, static_cast<uint16_t>(m_Port), m_NameBuffer, m_RelayBuffer });
        }

        ImGui::SameLine();

        if (Kit::Tile("join", ICON_MD_LOGIN, "Join", "With a friend's code", s_Tile, false, m_Unsupported.empty()))
            m_FocusJoin = true;

        Kit::Gap(8.f);
        DrawJoinBox();
        Kit::EndCard();

        Kit::Gap(c_Between);
        Kit::BeginCard("##FriendsCard", p_Width);
        DrawSteamFriends(false);
        Kit::EndCard();

        Kit::Gap(c_Between);
        Kit::BeginCard("##You", p_Width);
        Kit::BeginRow("Your name", nullptr, Kit::S(210.f));
        ImGui::SetNextItemWidth(Kit::S(210.f));
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(Kit::S(10.f), std::floor((Kit::S(28.f) - ImGui::GetFontSize()) * 0.5f)));

        if (ImGui::InputText("##Name", m_NameBuffer, sizeof(m_NameBuffer)))
            SaveSettings();

        ImGui::PopStyleVar();
        Kit::EndRow();

        std::string s_Tailscale;
        {
            std::lock_guard s_Lock(m_StatusMutex);
            s_Tailscale = m_TailscaleAddress;
        }

        if (!m_LanAddress.empty())
            Kit::Caption("Address of this PC on your network: %s", Hide(m_LanAddress).c_str());

        if (!s_Tailscale.empty()) {
            Kit::Caption("Tailscale: %s", Hide(s_Tailscale).c_str());

            if (Kit::Button(ICON_MD_CONTENT_COPY " Copy the Tailscale address", Kit::Style::Ghost, 0.f, Kit::S(28.f))) {
                ImGui::SetClipboardText(s_Tailscale.c_str());
                m_TailscaleCopied = true;
            }
        }

        Kit::EndCard();
        return;
    }

    // Hosting, nobody in yet: the ways for the partner to come in.
    if (s_Hosting && p_Status.state != coop::SessionState::Connected) {
        Kit::BeginCard("##Waiting", p_Width);
        Kit::Heading("Waiting for your partner");
        Kit::Caption("Invite a Steam friend, or give them the join code. They can join from the menus or from a mission.");

        if (p_Relay) {
            Kit::Gap(8.f);

            if (p_Relay->phase == coop::RelayState::Phase::Ready) {
                if (m_AutoCopyCode && m_CopiedCode != p_Relay->code) {
                    m_CopiedCode = p_Relay->code;
                    ImGui::SetClipboardText(p_Relay->code.c_str());
                    m_CodeCopied = true;
                }

                const std::string s_Code = m_Streamer ? "------" : p_Relay->code;
                ImFont* s_Font = Kit::Font(Kit::Weight::Bold);
                const float s_Size = Kit::FontPx(2.1f), s_Spacing = Kit::S(5.f), s_H = Kit::S(56.f);
                const ImVec2 s_At = ImGui::GetCursorScreenPos();
                const float s_W = Kit::SpacedWidth(s_Font, s_Size, s_Code, s_Spacing) + Kit::S(32.f);
                ImGui::GetWindowDrawList()->AddRectFilled(s_At, ImVec2(s_At.x + s_W, s_At.y + s_H), Kit::Col(Kit::c_Back), Kit::S(8.f));
                Kit::SpacedText(ImGui::GetWindowDrawList(), s_Font, s_Size, ImVec2(s_At.x + Kit::S(16.f), s_At.y + (s_H - s_Size) * 0.5f), Kit::Col(Kit::c_Gold), s_Code, s_Spacing);
                ImGui::Dummy(ImVec2(s_W, s_H));
                ImGui::SameLine();

                if (Kit::Button(ICON_MD_CONTENT_COPY " Copy", Kit::Style::Secondary, 0.f, s_H))
                    ImGui::SetClipboardText(p_Relay->code.c_str());

                ImGui::SameLine();

                if (Kit::Button(ICON_MD_SHARE " Copy an invite", Kit::Style::Ghost, 0.f, s_H)) {
                    const std::string s_Invite = "Join me in HITMAN Co-op " + std::string(c_ModVersion) + ": press " + WindowKey() + " and type the join code " + p_Relay->code + ".";
                    ImGui::SetClipboardText(s_Invite.c_str());
                }
            }
            else if (p_Relay->phase == coop::RelayState::Phase::Connecting)
                Kit::Caption("Getting a join code from the co-op server...");
            else
                Kit::Coloured(s_Palette.bad, "Co-op server: %s", p_Relay->error.c_str());
        }

        Kit::Gap(8.f);

        if (Kit::Button("Stop hosting", Kit::Style::Secondary))
            PushCommand({ Command::Kind::Leave });

        Kit::EndCard();
        Kit::Gap(c_Between);
        Kit::BeginCard("##InviteCard", p_Width);
        DrawSteamFriends(true);
        Kit::EndCard();
        return;
    }

    if (p_Status.state != coop::SessionState::Connected) {
        Kit::BeginCard("##Connecting", p_Width);
        Kit::Heading("Connecting...");
        uint64_t s_Friend = 0;

        if (m_LastJoin && SteamLink::ParseAddress(m_LastJoin->address, s_Friend))
            Kit::Caption("To %s, through Steam.", SteamLink::NameOf(s_Friend).c_str());
        else
            Kit::Caption("To %s.", m_Streamer ? "your partner" : (m_LastJoin ? m_LastJoin->address.c_str() : "your partner"));

        Kit::Gap(8.f);

        if (Kit::Button("Cancel", Kit::Style::Secondary))
            PushCommand({ Command::Kind::Leave });

        Kit::EndCard();
        return;
    }

    // ---- Together.
    bool s_Waiting;
    int s_Ready;
    {
        std::lock_guard s_Lock(m_StatusMutex);
        s_Waiting = m_OverlayWaiting;
        s_Ready = m_OverlayReady;
    }

    Kit::BeginCard("##Partner", p_Width);
    {
        // Their initial in their colour, their name, and under it how things are between the two games.
        const ImVec2 s_At = ImGui::GetCursorScreenPos();
        const float s_R = Kit::S(24.f), s_W = ImGui::GetContentRegionAvail().x;
        ImDrawList* s_List = ImGui::GetWindowDrawList();
        s_List->AddCircleFilled(ImVec2(s_At.x + s_R, s_At.y + s_R), s_R, Kit::Col(Kit::c_Partner, 0.20f), 48);
        const std::string s_Name = p_Status.peerName.empty() ? std::string("Partner") : p_Status.peerName;
        size_t s_First = 1;

        while (s_First < s_Name.size() && (static_cast<unsigned char>(s_Name[s_First]) & 0xC0) == 0x80)
            ++s_First;

        const std::string s_Initial = Kit::Upper(s_Name.substr(0, s_First));
        Kit::Line(s_List, Kit::Weight::Bold, 1.35f, ImVec2(s_At.x + s_R - Kit::TextWidth(Kit::Weight::Bold, 1.35f, s_Initial.c_str()) * 0.5f, s_At.y + s_R - Kit::FontPx(1.35f) * 0.5f),
            Kit::Col(Kit::c_Partner), s_Initial);
        const float s_X = s_At.x + s_R * 2.f + Kit::S(14.f);
        Kit::Line(s_List, Kit::Weight::Bold, 1.3f, ImVec2(s_X, s_At.y - Kit::S(1.f)), Kit::Col(Kit::c_Paper), s_Name, s_W - s_R * 2.f - Kit::S(20.f));
        ImGui::SetCursorScreenPos(ImVec2(s_X, s_At.y + Kit::S(26.f)));
        Kit::Pill(p_Status.synced ? "In the mission together" : p_InMission ? "In another mission" : "In the menus", p_Status.synced ? s_Palette.good : Kit::c_Gold);
        ImGui::SameLine();
        const bool s_Slow = p_Status.stats.pingMs >= 90.f || p_Status.stats.lossPercent >= 2.f;
        char s_Ping[48];
        std::snprintf(s_Ping, sizeof(s_Ping), p_Status.stats.lossPercent >= 2.f ? "%.0f ms, %.0f%% lost" : p_Status.stats.pingMs < 1.f ? "under 1 ms" : "%.0f ms", p_Status.stats.pingMs,
            p_Status.stats.lossPercent);
        Kit::Pill(s_Ping, s_Slow ? (p_Status.stats.pingMs >= 180.f ? s_Palette.bad : Kit::c_Gold) : Kit::c_Muted);
    }

    // How in step the two games are, from the last check (every 10 s, see Session::FinishNpcCheck).
    if (p_Status.synced && p_Status.npcCheck.at > 0.0 && p_Status.npcCheck.compared > 0) {
        const auto& c = p_Status.npcCheck;
        const size_t s_Same = c.same + c.fewMetres;
        const float s_Share = static_cast<float>(s_Same) / static_cast<float>(c.compared);
        Kit::Gap(10.f);
        Kit::Coloured(c.outOfPlace == 0 ? Kit::c_Muted : s_Share > 0.9f ? Kit::c_Gold : s_Palette.bad, "%zu of %zu people in the mission are in the same place in both games.", s_Same, c.compared);

        if (ImGui::IsItemHovered() && !c.worst.empty())
            ImGui::SetTooltip("Furthest apart: %s", c.worst.c_str());
    }

    if (p_Status.role == coop::SessionRole::Client && !p_Status.hostScene.Empty() && !p_Status.synced)
        Kit::Text("%s is in %s. %s", p_Status.peerName.c_str(), coop::LocationDisplayName(p_Status.hostScene.Location()).c_str(),
            m_FollowHost ? "Start any mission there and you'll be taken into theirs." : "Start the same mission to join them.");

    if (s_Hosting && !p_Status.peerScene.Empty() && !p_Status.synced)
        Kit::Text("%s is in %s. Play a location you both own.", p_Status.peerName.c_str(), coop::LocationDisplayName(p_Status.peerScene.Location()).c_str());

    if (s_Waiting) {
        Kit::Gap(6.f);

        if (Kit::Button(ICON_MD_PLAY_ARROW " Start without waiting for them", Kit::Style::Primary))
            m_SkipWait = true;
    }

    Kit::EndCard();
    Kit::Gap(c_Between);

    // Teamwork, each with its key.
    Kit::BeginCard("##Teamwork", p_Width);
    Kit::Heading("Teamwork");
    {
        const auto Key = [](Hotkeys::Action p_Action) { return Hotkeys::Words(p_Action); };
        const float s_Space = ImGui::GetStyle().ItemSpacing.x;
        const float s_Third = std::floor((ImGui::GetContentRegionAvail().x - s_Space * 2.f) / 3.f);
        const float s_Quarter = std::floor((ImGui::GetContentRegionAvail().x - s_Space * 3.f) / 4.f);
        const auto Do = [&](const std::string& p_Label, const std::string& p_Key, bool p_Enabled, const char* p_Tip, Command p_Command, float p_W, bool p_Main = false) {
            if (Kit::Button(p_Label.c_str(), p_Main ? Kit::Style::Primary : Kit::Style::Secondary, p_W, Kit::S(38.f), p_Enabled))
                PushCommand(p_Command);

            if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
                ImGui::SetTooltip("%s%s", p_Tip, p_Key.empty() ? "" : ("\nKey: " + p_Key).c_str());
        };
        const bool s_Synced = p_Status.synced;
        Do(ICON_MD_NEAR_ME " Regroup", Key(Hotkeys::Action::Regroup), s_Synced, "Puts you right behind your partner (every 10 s at most).", { Command::Kind::Regroup }, s_Third);
        ImGui::SameLine();
        Do(ICON_MD_CALL_RECEIVED " Come to me", Key(Hotkeys::Action::ComeHere), s_Synced, "Asks your partner to come to you.", { Command::Kind::ComeHere }, s_Third);
        ImGui::SameLine();
        Do(ICON_MD_MY_LOCATION " Where are you?", Key(Hotkeys::Action::WhereAreYou), s_Synced, "Both name tags pulse for a few seconds.", { Command::Kind::Ping }, s_Third);
        const float s_Half = std::floor((ImGui::GetContentRegionAvail().x - s_Space) * 0.5f);
        Do(s_Ready == 2 ? ICON_MD_HOW_TO_REG " I'm ready" : ICON_MD_HOW_TO_REG " Ready check", Key(Hotkeys::Action::ReadyCheck), true,
            "Asks your partner if they're ready. When they asked: answers yes.", { Command::Kind::ReadyCheck }, s_Half, s_Ready == 2);
        ImGui::SameLine();
        Do(ICON_MD_TIMER " Count down 3-2-1", Key(Hotkeys::Action::Countdown), true, "Reaches GO on both screens at the same moment, for a double hit.",
            { Command::Kind::Countdown }, s_Half);

        for (int i = 0; i < Signal_Count; ++i) {
            Command s_Signal { Command::Kind::Signal };
            s_Signal.value = i;
            static constexpr const char* c_Short[Signal_Count] = { "OK", "Wait", "Help", "Look" };

            if (i > 0)
                ImGui::SameLine();

            Do(std::string(c_SignalIcons[i]) + " " + c_Short[i], Key(static_cast<Hotkeys::Action>(static_cast<int>(Hotkeys::Action::SignalOk) + i)), s_Synced,
                "Shows over your head on your partner's screen.", s_Signal, s_Quarter);
        }
    }
    Kit::EndCard();
    Kit::Gap(c_Between);

    Kit::BeginCard("##QuickMessages", p_Width);
    Kit::Heading("Quick messages");
    {
        const float s_Half = std::floor((ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) * 0.5f);

        for (int i = 0; i < 8; ++i) {
            const std::string s_Words = m_QuickBuffers[i][0] ? m_QuickBuffers[i] : c_DefaultQuickMessages[i];

            if (i % 2)
                ImGui::SameLine();

            if (Kit::Button((s_Words + "##quick" + std::to_string(i)).c_str(), Kit::Style::Secondary, s_Half, Kit::S(32.f)))
                PushCommand({ Command::Kind::QuickChat, s_Words });
        }
    }
    Kit::EndCard();
    Kit::Gap(c_Between);

    Kit::BeginCard("##Leave", p_Width);

    if (Kit::Button(ICON_MD_LOGOUT " Leave", Kit::Style::Secondary))
        PushCommand({ Command::Kind::Leave });

    if (s_Hosting) {
        ImGui::SameLine();

        if (Kit::Button("Remove partner", Kit::Style::Danger))
            ImGui::OpenPopup("##Kick");

        if (ImGui::BeginPopup("##Kick")) {
            Kit::PushFont(Kit::Weight::Regular);
            ImGui::Text("Send %s out of your session?", p_Status.peerName.c_str());

            if (Kit::Button("Yes, remove them", Kit::Style::Primary)) {
                PushCommand({ Command::Kind::Kick });
                ImGui::CloseCurrentPopup();
            }

            ImGui::SameLine();

            if (Kit::Button("Cancel", Kit::Style::Secondary))
                ImGui::CloseCurrentPopup();

            Kit::PopFont();
            ImGui::EndPopup();
        }
    }

    ImGui::SameLine();

    if (Kit::Button(m_ShowLink ? "Hide the connection" : "Connection details", Kit::Style::Ghost))
        m_ShowLink = !m_ShowLink;

    if (m_ShowLink) {
        const std::string& s_Address = p_Status.peerAddress;
        const char* s_Via = s_Address.rfind("steam:", 0) == 0 ? "Steam" : s_Address.rfind("relay", 0) == 0 ? "the co-op server" : "a direct connection";
        Kit::Caption("Over %s (%s). %s has HITMAN Co-op %s on game %s.", s_Via, Hide(s_Address).c_str(), p_Status.peerName.c_str(),
            p_Status.peerModVersion.empty() ? "?" : p_Status.peerModVersion.c_str(), p_Status.peerGameVersion.empty() ? "?" : p_Status.peerGameVersion.c_str());

        if (p_Status.lineKnown)
            Kit::Caption("There and back %.1f ms (best %.1f, varies by %.1f), %.1f%% lost. You see %s %.0f ms behind, the people their game runs %.0f ms.", p_Status.line.rttMs,
                p_Status.line.bestMs, p_Status.line.jitterMs, p_Status.stats.lossPercent, p_Status.peerName.c_str(), p_Status.playbackDelayMs, p_Status.npcDelayMs);
        else
            Kit::Caption("There and back %.0f ms, %.1f%% lost. You see %s %.0f ms behind, the people their game runs %.0f ms.", p_Status.stats.pingMs,
                p_Status.stats.lossPercent, p_Status.peerName.c_str(), p_Status.playbackDelayMs, p_Status.npcDelayMs);

        static constexpr const char* c_Detail[] = { "low", "normal", "high", "all of it" };
        Kit::Caption("Sending %.0f kbit/s, detail: %s. Sent %.1f MB, received %.1f MB, %llu sent again.", p_Status.sendKbps, c_Detail[std::clamp(p_Status.quality, 0, 3)],
            p_Status.stats.bytesSent / 1048576.0, p_Status.stats.bytesReceived / 1048576.0, static_cast<unsigned long long>(p_Status.stats.resends));

        if (m_SplitScreen && m_ShownTheirFps > 0.f)
            Kit::Caption("This game: %.0f frames a second%s. The other: %.0f.", static_cast<double>(m_ShownFps), m_ShownHeld ? " (it waits for the other)" : "",
                static_cast<double>(m_ShownTheirFps));

        Kit::Caption("People: %zu followed, %zu run by the other game, %zu by the client. The mod takes %.2f ms a frame%s.", p_Status.npcsTracked, p_Status.npcsPuppeted,
            p_Status.npcsOwnedByClient, static_cast<double>(m_ModCostMs.load()), m_SlowMode ? " (slow frames: it does less)" : "");

        if (!m_PingHistory.empty()) {
            std::vector<float> s_Values(m_PingHistory.begin(), m_PingHistory.end());
            Kit::PushFont(Kit::Weight::Regular, 0.84f);
            ImGui::PlotLines("##Ping", s_Values.data(), static_cast<int>(s_Values.size()), 0, "ping, last minute", 0.f,
                std::max(100.f, *std::max_element(s_Values.begin(), s_Values.end()) * 1.2f), ImVec2(-FLT_MIN, Kit::S(56.f)));
            Kit::PopFont();
        }
    }

    Kit::EndCard();
}

// Home's right side: the settings that matter while playing, one click each.
void HitmanCoop::DrawQuickSettings(float p_Width) {
    bool s_Changed = false;
    Kit::BeginCard("##Quick", p_Width);
    Kit::Heading("Playing together");
    s_Changed |= Kit::Switch("Pause together", nullptr, &m_PauseTogether);
    s_Changed |= Kit::Switch("Start missions together", nullptr, &m_WaitForPartner);
    s_Changed |= Kit::Switch("Follow the host into missions", nullptr, &m_FollowHost);
    bool s_Gear = m_ShareShots && m_ShareNpcGuns && m_ShareGadgets;

    if (Kit::Switch("Shots, bullet holes and gadgets for both", nullptr, &s_Gear)) {
        m_ShareShots = m_ShareNpcGuns = m_ShareGadgets = s_Gear;
        s_Changed = true;
    }

    s_Changed |= Kit::Switch("Guards join your partner's fights", nullptr, &m_JoinFights);
    s_Changed |= DrawTestSettings(false);
    Kit::EndCard();

    Kit::Gap(c_Between);
    Kit::BeginCard("##QuickScreen", p_Width);
    Kit::Heading("On my screen");

    // (Two games on 16 GB with a browser open: told where it is seen, with what helps.)
    if (const float s_Left = m_MemoryLow; s_Left >= 0.f)
        Kit::Coloured(Kit::c_Gold, "This PC has only %.1f GB of memory left. Close your browser and other programs, or the game will freeze now and then.", static_cast<double>(s_Left));

    if (m_SplitScreen)
        s_Changed |= Kit::Switch("Same frame rate in both games", nullptr, &m_EvenFrames);

    // Everything the mod writes, in the menu and over the game.
    if (Kit::Stepper("Text size", nullptr, &m_WindowScale, 0.8f, 1.6f, 0.1f, "%.0f%%", 100.f)) {
        m_HudScale = std::clamp(m_WindowScale, 0.8f, 1.7f);
        m_OverlayScale = m_WindowScale;
        s_Changed = true;
    }

    s_Changed |= Kit::Switch("Partner's status", nullptr, &m_ShowHud);
    s_Changed |= Kit::Switch("Radar", nullptr, &m_ShowRadar);
    s_Changed |= Kit::Switch("Name over partner's head", nullptr, &m_ShowNameTag);
    s_Changed |= Kit::Switch("Partner glows in Instinct", nullptr, &m_ShowSilhouette);
    s_Changed |= Kit::Switch("Notifications", nullptr, &m_ShowToasts);
    s_Changed |= Kit::Switch("Sounds", nullptr, &m_Sounds);
    Kit::EndCard();

    if (s_Changed) {
        ApplySettings();
        SaveSettings();
    }
}

void HitmanCoop::DrawHome(const coop::SessionStatus& p_Status, bool p_InMission, const std::optional<coop::RelayState>& p_Relay) {
    const float s_Avail = ImGui::GetContentRegionAvail().x;
    const float s_Between = Kit::S(c_Between);
    const bool s_Beside = s_Avail >= Kit::S(700.f);
    const float s_Left = s_Beside ? std::floor((s_Avail - s_Between) * 0.55f) : s_Avail;

    ImGui::BeginGroup();
    DrawSession(p_Status, p_InMission, p_Relay, s_Left);
    ImGui::EndGroup();

    if (s_Beside)
        ImGui::SameLine(0.f, s_Between);
    else
        Kit::Gap(c_Between);

    ImGui::BeginGroup();
    DrawQuickSettings(s_Beside ? s_Avail - s_Between - s_Left : s_Avail);
    ImGui::EndGroup();
}

void HitmanCoop::DrawChatTab(const coop::SessionStatus& p_Status) {
    const auto s_Lines = m_World.CopyChat();
    m_ChatSeen = m_World.PartnerChatCount(); // read now
    const double s_Now = Now();
    const bool s_Connected = p_Status.state == coop::SessionState::Connected;
    const float s_Space = ImGui::GetStyle().ItemSpacing.x;

    // The quick messages under the box: how many lines they take.
    const float s_ChipH = Kit::S(30.f), s_Width = ImGui::GetContentRegionAvail().x;
    std::array<std::string, 8> s_Quick;
    std::array<bool, 8> s_NewLine {};
    int s_ChipLines = 1;
    float s_X = 0.f;

    for (int i = 0; i < 8; ++i) {
        s_Quick[i] = m_QuickBuffers[i][0] ? m_QuickBuffers[i] : c_DefaultQuickMessages[i];
        const float s_W = Kit::TextWidth(Kit::Weight::Medium, 0.97f, s_Quick[i].c_str()) + Kit::S(30.f);

        if (s_X > 0.f && s_X + s_W > s_Width) {
            s_NewLine[i] = true;
            ++s_ChipLines;
            s_X = 0.f;
        }

        s_X += s_W + s_Space;
    }

    const float s_BoxH = Kit::S(38.f);
    const float s_Under = s_BoxH + Kit::S(10.f) + static_cast<float>(s_ChipLines) * (s_ChipH + ImGui::GetStyle().ItemSpacing.y) + ImGui::GetStyle().ItemSpacing.y * 2.f;
    const float s_LogH = std::max(Kit::S(120.f), ImGui::GetContentRegionAvail().y - s_Under);
    Kit::BeginCard("##Log", 0.f, s_LogH);
    ImGui::BeginChild("##Lines", ImVec2(0.f, 0.f), ImGuiChildFlags_None);

    if (s_Lines.empty())
        Kit::Caption("Say hello. Your partner sees your messages on their screen.");

    const float s_Full = ImGui::GetContentRegionAvail().x;

    for (const auto& s_Line : s_Lines) {
        // Ours on the right, theirs on the left, each in a bubble as wide as it needs.
        const float s_Pad = Kit::S(12.f), s_Most = s_Full * 0.72f;
        const auto s_Wrapped = Kit::Wrap(Kit::Font(Kit::Weight::Regular), Kit::FontPx(1.f), s_Line.text, s_Most - s_Pad * 2.f);
        const std::string s_Who = (s_Line.ours ? std::string("You") : p_Status.peerName.empty() ? std::string("Partner") : p_Status.peerName) + ", " + Clock(s_Now - s_Line.time) + " ago";
        float s_W = Kit::TextWidth(Kit::Weight::Regular, 0.8f, s_Who.c_str());

        for (const auto& s_Part : s_Wrapped)
            s_W = std::max(s_W, Kit::TextWidth(Kit::Weight::Regular, 1.f, s_Part.c_str()));

        s_W += s_Pad * 2.f;
        const float s_LineH = Kit::FontPx(1.f) * 1.3f;
        const float s_H = Kit::S(9.f) * 2.f + Kit::FontPx(0.8f) + Kit::S(4.f) + s_LineH * static_cast<float>(s_Wrapped.size());
        const ImVec2 s_At = ImGui::GetCursorScreenPos();
        const float s_Left = s_Line.ours ? s_At.x + s_Full - s_W - Kit::S(6.f) : s_At.x;
        ImDrawList* s_List = ImGui::GetWindowDrawList();
        s_List->AddRectFilled(ImVec2(s_Left, s_At.y), ImVec2(s_Left + s_W, s_At.y + s_H), s_Line.ours ? Kit::Col(Kit::c_Raised) : Kit::Col(Kit::c_Partner, 0.14f), Kit::S(10.f));
        Kit::Line(s_List, Kit::Weight::Regular, 0.8f, ImVec2(s_Left + s_Pad, s_At.y + Kit::S(8.f)), Kit::Col(s_Line.ours ? Kit::c_Muted : Kit::c_Partner), s_Who);

        for (size_t i = 0; i < s_Wrapped.size(); ++i)
            Kit::Line(s_List, Kit::Weight::Regular, 1.f, ImVec2(s_Left + s_Pad, s_At.y + Kit::S(12.f) + Kit::FontPx(0.8f) + s_LineH * static_cast<float>(i)),
                Kit::Col(s_Line.quick ? Kit::c_Gold : Kit::c_Paper), s_Wrapped[i]);

        ImGui::Dummy(ImVec2(s_Full, s_H + Kit::S(4.f)));
    }

    // A new line (by when it was written: the log keeps its last lines only, so its length
    // stops changing once full and new messages didn't scroll into view).
    const double s_Last = s_Lines.empty() ? 0.0 : s_Lines.back().time;

    if (s_Last != m_ChatLastShown)
        ImGui::SetScrollHereY(1.f);

    m_ChatLastShown = s_Last;
    ImGui::EndChild();
    Kit::EndCard();
    Kit::Gap(10.f);

    const float s_SendW = Kit::S(84.f), s_ClearW = Kit::S(40.f);
    ImGui::BeginDisabled(!s_Connected);
    ImGui::SetNextItemWidth(s_Width - s_SendW - s_ClearW - s_Space * 2.f);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(Kit::S(12.f), std::floor((s_BoxH - ImGui::GetFontSize()) * 0.5f)));

    if (ImGui::InputTextWithHint("##Chat", s_Connected ? "Type a message, Enter sends it" : "Opens when your partner is connected", m_ChatBuffer,
            sizeof(m_ChatBuffer), ImGuiInputTextFlags_EnterReturnsTrue) && m_ChatBuffer[0]) {
        PushCommand({ Command::Kind::Chat, m_ChatBuffer });
        m_ChatBuffer[0] = '\0';
        ImGui::SetKeyboardFocusHere(-1);
    }

    ImGui::PopStyleVar();
    ImGui::SameLine();

    if (Kit::Button("Send", Kit::Style::Primary, s_SendW, s_BoxH, s_Connected && m_ChatBuffer[0]) && m_ChatBuffer[0]) {
        PushCommand({ Command::Kind::Chat, m_ChatBuffer });
        m_ChatBuffer[0] = '\0';
    }

    ImGui::EndDisabled();
    ImGui::SameLine();

    if (Kit::Button(ICON_MD_DELETE_SWEEP "##clearchat", Kit::Style::Ghost, s_ClearW, s_BoxH))
        m_World.ClearChat();

    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Clear the chat");

    // Quick messages (yours, as written under Settings).
    for (int i = 0; i < 8; ++i) {
        if (i > 0 && !s_NewLine[i])
            ImGui::SameLine();

        if (Kit::Button((s_Quick[i] + "##quick" + std::to_string(i)).c_str(), Kit::Style::Secondary, 0.f, s_ChipH, s_Connected))
            PushCommand({ Command::Kind::QuickChat, s_Quick[i] });
    }
}

namespace {
    // Two players' numbers side by side.
    void StatsTable(const coop::PlayerStats& p_Ours, const coop::PlayerStats* p_Theirs, const std::string& p_Partner) {
        struct Row {
            const char* name;
            uint16_t coop::PlayerStats::*field;
        };
        static constexpr Row c_Rows[] = {
            { "Targets", &coop::PlayerStats::targets }, { "Other kills", &coop::PlayerStats::nonTargetKills }, { "Knocked out", &coop::PlayerStats::knockouts },
            { "Spotted", &coop::PlayerStats::spotted }, { "Bodies found", &coop::PlayerStats::bodiesFound }, { "Caught on camera", &coop::PlayerStats::recorded },
            { "Challenges", &coop::PlayerStats::challenges },
        };
        ImDrawList* s_List = ImGui::GetWindowDrawList();
        const float s_W = std::max(ImGui::GetContentRegionAvail().x, Kit::S(300.f)), s_H = Kit::S(30.f), s_Col = Kit::S(92.f);
        ImVec2 s_At = ImGui::GetCursorScreenPos();
        const auto Right = [&](float p_X, const std::string& p_Text, const ImVec4& p_Colour, Kit::Weight p_Weight, float p_Size) {
            const float s_Tw = std::min(Kit::TextWidth(p_Weight, p_Size, p_Text.c_str()), s_Col - Kit::S(8.f));
            Kit::Line(s_List, p_Weight, p_Size, ImVec2(p_X - s_Tw, s_At.y + (s_H - Kit::FontPx(p_Size)) * 0.5f), Kit::Col(p_Colour), p_Text, s_Col - Kit::S(8.f));
        };
        Right(s_At.x + s_W - s_Col, "You", Kit::c_Muted, Kit::Weight::Medium, 0.88f);
        Right(s_At.x + s_W, p_Partner, Kit::c_Partner, Kit::Weight::Medium, 0.88f);
        s_At.y += s_H;

        for (const Row& r : c_Rows) {
            s_List->AddLine(s_At, ImVec2(s_At.x + s_W, s_At.y), Kit::Col(Kit::c_Line));
            Kit::Line(s_List, Kit::Weight::Regular, 1.f, ImVec2(s_At.x, s_At.y + (s_H - Kit::FontPx(1.f)) * 0.5f), Kit::Col(Kit::c_Paper), r.name);
            const auto Number = [&](float p_X, int p_Value) { Right(p_X, p_Value < 0 ? "-" : std::to_string(p_Value), p_Value > 0 ? Kit::c_Paper : Kit::c_Faint, Kit::Weight::Bold, 1.05f); };
            Number(s_At.x + s_W - s_Col, p_Ours.*r.field);
            Number(s_At.x + s_W, p_Theirs ? p_Theirs->*r.field : -1);
            s_At.y += s_H;
        }

        ImGui::Dummy(ImVec2(s_W, s_H * static_cast<float>(std::size(c_Rows) + 1)));
    }
}

namespace {
    // A card in the middle at the top of the screen, over the game.
    bool BeginScreenCard(const char* p_Id, float p_Points) {
        const ImGuiViewport* s_View = ImGui::GetMainViewport();
        const float s_W = std::min(Kit::S(p_Points), s_View->Size.x - 40.f);
        Kit::PushTheme();
        Kit::PushFont(Kit::Weight::Regular);
        ImGui::SetNextWindowPos(ImVec2(s_View->Pos.x + s_View->Size.x * 0.5f, s_View->Pos.y + 40.f), ImGuiCond_Always, ImVec2(0.5f, 0.f));
        ImGui::SetNextWindowSizeConstraints(ImVec2(s_W, 0.f), ImVec2(s_W, s_View->Size.y * 0.8f));
        ImGui::SetNextWindowBgAlpha(0.92f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(Kit::S(18.f), Kit::S(14.f)));
        const bool s_Open = ImGui::Begin(p_Id, nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoInputs |
            ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoSavedSettings);
        ImGui::PopStyleVar();
        return s_Open;
    }

    void EndScreenCard() {
        ImGui::End();
        Kit::PopFont();
        Kit::PopTheme();
    }
}

// What's new in the version the mod just updated itself to: for a while on its first start.
void HitmanCoop::DrawWhatsNew() {
    std::string s_Notes;

    {
        std::lock_guard s_Lock(m_StatusMutex);
        s_Notes = m_WhatsNew;
    }

    if (s_Notes.empty() || m_HideOverlay)
        return;

    if (m_WhatsNewAt < 0.0)
        m_WhatsNewAt = Now();

    if (Now() - m_WhatsNewAt > 45.0)
        return;

    if (BeginScreenCard("##HitmanCoopWhatsNew", 560.f)) {
        Kit::Heading(("HITMAN Co-op is now " + std::string(c_ModVersion)).c_str());
        Kit::Text("%s", s_Notes.c_str());
        Kit::Caption("Also in the co-op menu, under Help.");
    }

    EndScreenCard();
}

// The mission's end: both players side by side, for half a minute.
void HitmanCoop::DrawSummary() {
    Summary s_Summary;

    {
        std::lock_guard s_Lock(m_StatusMutex);
        s_Summary = m_Summary;
    }

    if (Now() - s_Summary.at > 30.0 || m_HideOverlay)
        return;

    if (BeginScreenCard("##HitmanCoopSummary", 420.f)) {
        const Palette s_Palette = Colours(m_ColourBlind);
        Kit::Heading(("Mission complete in " + Clock(s_Summary.seconds)).c_str());
        StatsTable(s_Summary.ours.stats, s_Summary.theirsKnown ? &s_Summary.theirs.stats : nullptr, s_Summary.partner.empty() ? "Partner" : s_Summary.partner);
        Kit::Gap(6.f);

        if (s_Summary.silentAssassin.empty())
            Kit::Coloured(s_Palette.good, "Silent Assassin as a team, as far as co-op can tell");
        else
            Kit::Coloured(Kit::c_Gold, "No Silent Assassin: %s", s_Summary.silentAssassin.c_str());
    }

    EndScreenCard();
}

void HitmanCoop::DrawMissionTab(const coop::SessionStatus& p_Status) {
    coop::MsgPlayerState s_Ours;
    Record s_Record;

    {
        std::lock_guard s_Lock(m_StatusMutex);
        s_Ours = m_OverlayOurs;
        s_Record = m_Record;
    }

    const bool s_Theirs = p_Status.peerStateKnown;
    const Palette s_Palette = Colours(m_ColourBlind);
    const float s_Avail = ImGui::GetContentRegionAvail().x, s_Between = Kit::S(c_Between);
    const bool s_Beside = s_Avail >= Kit::S(700.f);
    const float s_Left = s_Beside ? std::floor((s_Avail - s_Between) * 0.5f) : s_Avail;

    ImGui::BeginGroup();
    Kit::BeginCard("##Stats", s_Left);
    Kit::Heading("This mission");
    StatsTable(s_Ours.stats, s_Theirs ? &p_Status.peerState.stats : nullptr, s_Theirs ? p_Status.peerName : "Partner");
    Kit::Gap(6.f);
    const std::string s_Broken = coop::GameEvents::SilentAssassinBroken(s_Ours, s_Theirs ? p_Status.peerState : coop::MsgPlayerState {});

    if (s_Broken.empty())
        Kit::Coloured(s_Palette.good, "Silent Assassin as a team: still possible");
    else
        Kit::Coloured(Kit::c_Gold, "Silent Assassin as a team: lost (%s)", s_Broken.c_str());

    Kit::Caption("Worked out from both games. The game's own score is final.");
    Kit::EndCard();
    Kit::Gap(c_Between);
    Kit::BeginCard("##Record", s_Left);
    Kit::Heading("Your co-op record");
    Kit::Text("%d missions together, %d of them as Silent Assassins, %s played.", s_Record.missions, s_Record.silentAssassins, Clock(s_Record.seconds).c_str());
    Kit::Caption("Your part: %d kills (%d targets) and %d knock-outs.", s_Record.kills, s_Record.targets, s_Record.knockouts);
    Kit::EndCard();
    ImGui::EndGroup();

    if (s_Beside)
        ImGui::SameLine(0.f, s_Between);
    else
        Kit::Gap(c_Between);

    ImGui::BeginGroup();
    Kit::BeginCard("##History", s_Beside ? s_Avail - s_Between - s_Left : s_Avail, s_Beside ? ImGui::GetContentRegionAvail().y : Kit::S(280.f));
    Kit::Heading("What happened");
    DrawHistory();
    Kit::EndCard();
    ImGui::EndGroup();
}

void HitmanCoop::DrawHistory() {
    const auto s_History = m_World.CopyHistory();
    const double s_Now = Now();
    const Palette s_Palette = Colours(m_ColourBlind);
    ImGui::BeginChild("##Lines", ImVec2(0.f, 0.f), ImGuiChildFlags_None);

    if (s_History.empty())
        Kit::Caption("Nothing yet.");

    for (auto s_It = s_History.rbegin(); s_It != s_History.rend(); ++s_It) {
        const ImVec4 s_Colour = s_It->kind == SdkWorld::ToastKind::Warning ? s_Palette.bad : s_It->kind == SdkWorld::ToastKind::Partner ? Kit::c_Partner :
            s_It->kind == SdkWorld::ToastKind::Chat ? Kit::c_Chat : Kit::c_Muted;
        const ImVec2 s_At = ImGui::GetCursorScreenPos();
        ImGui::GetWindowDrawList()->AddCircleFilled(ImVec2(s_At.x + Kit::S(4.f), s_At.y + Kit::FontPx(1.f) * 0.6f), Kit::S(3.5f), Kit::Col(s_Colour), 16);
        ImGui::Indent(Kit::S(18.f));
        Kit::Text(s_It->count > 1 ? "%s  x%d" : "%s", s_It->text.c_str(), s_It->count);
        Kit::Caption("%s ago", Clock(s_Now - s_It->time).c_str());
        ImGui::Unindent(Kit::S(18.f));
        Kit::Gap(8.f);
    }

    ImGui::EndChild();
}

// TEST VERSION: what only this one has. p_Full: on the Settings page, with their explanations.
bool HitmanCoop::DrawTestSettings(bool p_Full) {
    bool s_Changed = Kit::Switch(p_Full ? "Test: blood and bullet wounds" : "Blood and bullet wounds",
        p_Full ? "A bullet that hits someone in one game leaves its wound in the other." : nullptr, &m_World.m_ShowWounds);
    s_Changed |= Kit::Switch(p_Full ? "Test: partner's real suit" : "Partner's real suit",
        p_Full ? "47's own suits on your partner. Off counts from their next outfit." : nullptr, &m_World.m_SuitLook);
    return s_Changed;
}

void HitmanCoop::DrawSettingsTab() {
    bool s_Changed = false;
    struct Group {
        const char* icon;
        const char* name;
    };
    static constexpr Group c_Groups[] = {
        { ICON_MD_GROUPS, "Playing together" }, { ICON_MD_SYNC, "Shared by both games" }, { ICON_MD_DASHBOARD, "On my screen" }, { ICON_MD_PLACE, "Radar and marks" },
        { ICON_MD_NOTIFICATIONS, "Notifications" }, { ICON_MD_CHAT, "Quick messages" }, { ICON_MD_LAN, "Connection and speed" }, { ICON_MD_DESCRIPTION, "Log" },
    };
    m_SettingsPage = std::clamp(m_SettingsPage, 0, static_cast<int>(std::size(c_Groups)) - 1);
    const float s_Between = Kit::S(c_Between), s_ListW = Kit::S(214.f);

    ImGui::BeginChild("##Groups", ImVec2(s_ListW, 0.f), ImGuiChildFlags_None);

    for (int i = 0; i < static_cast<int>(std::size(c_Groups)); ++i)
        if (Kit::ListItem(c_Groups[i].icon, c_Groups[i].name, m_SettingsPage == i))
            m_SettingsPage = i;

    ImGui::EndChild();
    ImGui::SameLine(0.f, s_Between);
    ImGui::BeginChild("##Group", ImVec2(0.f, 0.f), ImGuiChildFlags_None);
    Kit::BeginCard("##Rows");
    Kit::Heading(c_Groups[m_SettingsPage].name);

    switch (m_SettingsPage) {
        case 0:
            s_Changed |= Kit::Switch("Pause together", "Your partner's pause menu pauses your game too.", &m_PauseTogether);
            s_Changed |= Kit::Switch("Keep going while they look at the map", "Their map, notebook or phone doesn't pause your game.", &m_MapNoPause, m_PauseTogether);
            s_Changed |= Kit::Switch("Start missions together", "Holds your mission until your partner has loaded in, 90 seconds at most.", &m_WaitForPartner);
            s_Changed |= Kit::Switch("Follow the host into missions", "Start any mission at the host's location and you're taken into theirs.", &m_FollowHost);
            s_Changed |= Kit::Switch("Reconnect by itself", "When the connection drops.", &m_AutoReconnect);
            Kit::Gap(4.f);

            if (Kit::Button("Show me the pause screen", Kit::Style::Ghost))
                m_PausePreviewUntil = Now() + 6.0;
            break;

        case 1:
            Kit::Caption("What happens in one game and shows in the other. Set these the same in both games.");
            Kit::Gap(4.f);
            s_Changed |= Kit::Switch("Shots", "Your partner's gun fires in your game too: flash, bang and bullet holes.", &m_ShareShots);
            s_Changed |= Kit::Switch("Guards' guns", "Guards draw, shoot and holster in both games.", &m_ShareNpcGuns);
            s_Changed |= Kit::Switch("Gadgets", "Explosives, gas, radios, thrown things, puddles and cases.", &m_ShareGadgets);
            s_Changed |= Kit::Switch("Guards join your partner's fights", "Everyone within 20 m of a fight takes part, whichever game runs them.", &m_JoinFights);
            s_Changed |= Kit::Switch("Spotting by the game's own eyes", "Who notices whom comes from the game. Off: from distance and angle.", &m_OwnEyes);
            s_Changed |= DrawTestSettings(true);
            break;

        case 2: {
            s_Changed |= Kit::Stepper("Menu text size", nullptr, &m_WindowScale, 0.8f, 1.6f, 0.1f, "%.0f%%", 100.f);
            s_Changed |= Kit::Stepper("Text size over the game", nullptr, &m_HudScale, 0.8f, 1.7f, 0.1f, "%.0f%%", 100.f);
            s_Changed |= Kit::Stepper("Name tag and mark size", nullptr, &m_OverlayScale, 0.8f, 2.f, 0.1f, "%.0f%%", 100.f);
            Kit::Rule();
            s_Changed |= Kit::Switch("Partner's status", "Their name, how far they are, and what they are up to, in a corner.", &m_ShowHud);
            static constexpr const char* c_Corners[] = { "Top right", "Top left", "Bottom right", "Bottom left" };
            s_Changed |= Kit::Choice("Corner", nullptr, &m_HudCorner, c_Corners, 4);
            s_Changed |= Kit::Stepper("Background", nullptr, &m_HudOpacity, 0.f, 1.f, 0.05f, "%.0f%%", 100.f);
            Kit::Rule();
            s_Changed |= Kit::Switch("Name over partner's head", nullptr, &m_ShowNameTag);
            s_Changed |= Kit::Switch("Partner glows in Instinct", "Purple, through walls, as the game shows its targets.", &m_ShowSilhouette);
            s_Changed |= Kit::Switch("Instinct is a toggle in my game", "Turn on if your game options say toggle and not hold.", &m_World.m_InstinctToggle);
            Kit::Rule();

            // Our colour: a few that read well, and any other.
            static constexpr uint32_t c_Swatches[] = { 0x6EC8FF, 0x7FD6A6, 0xF2C46D, 0xF59A6B, 0xF08AA8, 0xC9A7F5, 0xE8E4DC };
            const float s_Dot = Kit::S(26.f), s_Step = Kit::S(32.f);
            Kit::BeginRow("My colour", "Your partner sees your name and marks in it.", s_Step * static_cast<float>(std::size(c_Swatches) + 1));
            const uint32_t s_Is = m_ColourSetting;

            for (size_t i = 0; i < std::size(c_Swatches); ++i) {
                ImGui::PushID(static_cast<int>(i));
                const ImVec2 s_At = ImGui::GetCursorScreenPos();

                if (ImGui::InvisibleButton("##swatch", ImVec2(s_Dot, s_Dot))) {
                    m_Colour[0] = static_cast<float>((c_Swatches[i] >> 16) & 0xFF) / 255.f;
                    m_Colour[1] = static_cast<float>((c_Swatches[i] >> 8) & 0xFF) / 255.f;
                    m_Colour[2] = static_cast<float>(c_Swatches[i] & 0xFF) / 255.f;
                    s_Changed = true;
                }

                const ImVec2 s_Mid(s_At.x + s_Dot * 0.5f, s_At.y + s_Dot * 0.5f);
                ImGui::GetWindowDrawList()->AddCircleFilled(s_Mid, Kit::S(9.f), FromRgb(c_Swatches[i], 255), 24);

                if (s_Is == c_Swatches[i] || ImGui::IsItemHovered())
                    ImGui::GetWindowDrawList()->AddCircle(s_Mid, Kit::S(12.f), Kit::Col(Kit::c_Paper, s_Is == c_Swatches[i] ? 1.f : 0.4f), 24, Kit::S(2.f));

                ImGui::PopID();
                ImGui::SetCursorScreenPos(ImVec2(s_At.x + s_Step, s_At.y));
            }

            ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(Kit::S(4.f), std::floor((s_Dot - ImGui::GetFontSize()) * 0.5f)));
            s_Changed |= ImGui::ColorEdit3("##Colour", m_Colour, ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_NoLabel);
            ImGui::PopStyleVar();

            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("Any other colour");

            Kit::EndRow();
            s_Changed |= Kit::Switch("Colour-blind friendly", "Blue and orange for good and bad.", &m_ColourBlind);
            s_Changed |= Kit::Switch("Distances in feet", nullptr, &m_Feet);
            break;
        }

        case 3: {
            s_Changed |= Kit::Switch("Radar", "Where your partner and the marks are around you.", &m_ShowRadar);
            static constexpr const char* c_Ranges[] = { "25 m", "50 m", "100 m" };
            s_Changed |= Kit::Choice("Radar reach", nullptr, &m_RadarRange, c_Ranges, 3);
            s_Changed |= Kit::Stepper("Radar size", nullptr, &m_RadarSize, 0.6f, 2.f, 0.1f, "%.0f%%", 100.f);
            s_Changed |= Kit::Switch("Targets on the radar", "Makes the game easier.", &m_TargetAssist);
            s_Changed |= Kit::Switch("Compass at the top of the screen", nullptr, &m_ShowCompass);
            Kit::Rule();
            s_Changed |= Kit::Switch("Marks", (Hotkeys::Words(Hotkeys::Action::Mark) + " marks what you aim at. Twice quickly: danger. Again later: gone.").c_str(), &m_ShowMarks);
            s_Changed |= Kit::Stepper("Marks at once", nullptr, &m_MaxMarks, 1, 3, 1, "%d");
            s_Changed |= Kit::Stepper("A mark lasts", nullptr, &m_MarkSeconds, 10, 120, 10, "%d s");
            break;
        }

        case 4:
            s_Changed |= Kit::Switch("Notifications", "Short messages at the side of the screen.", &m_ShowToasts);
            s_Changed |= Kit::Stepper("On screen for", nullptr, &m_ToastSeconds, 3.f, 20.f, 1.f, "%.0f s");
            s_Changed |= Kit::Switch("Partner's kills and knock-outs", nullptr, &m_ToastKillFeed, m_ShowToasts);
            s_Changed |= Kit::Switch("Partner's challenges", nullptr, &m_ToastChallenges, m_ShowToasts);
            s_Changed |= Kit::Switch("Partner spotted or hunted", nullptr, &m_ToastAlerts, m_ShowToasts);
            s_Changed |= Kit::Switch("Chat messages", nullptr, &m_ToastChat, m_ShowToasts);
            Kit::Rule();
            s_Changed |= Kit::Switch("Sounds", "For your partner's messages, marks and warnings.", &m_Sounds);
            break;

        case 5:
            Kit::Caption("One key each in the mission (see Keys), or one click under Chat.");
            Kit::Gap(4.f);

            for (int i = 0; i < 8; ++i) {
                ImGui::PushID(i);
                ImGui::SetNextItemWidth(-FLT_MIN);
                s_Changed |= ImGui::InputTextWithHint("##Quick", c_DefaultQuickMessages[i], m_QuickBuffers[i], sizeof(m_QuickBuffers[i]));
                ImGui::PopID();
            }

            Kit::Gap(4.f);

            if (Kit::Button("Back to the standard messages", Kit::Style::Ghost)) {
                for (int i = 0; i < 8; ++i)
                    strncpy_s(m_QuickBuffers[i], c_DefaultQuickMessages[i], _TRUNCATE);

                s_Changed = true;
            }
            break;

        case 6: {
            static constexpr const char* c_Quality[] = { "Low", "Normal", "High", "Most", "Automatic" };

            if (m_SplitScreen)
                Kit::Caption("Split-screen always uses the most detail.");
            else
                s_Changed |= Kit::Choice("Detail sent about people", "Automatic sends as much as your connection carries.", &m_SyncQuality, c_Quality, 5);

            if (m_SplitScreen)
                s_Changed |= Kit::Switch("Same frame rate in both games", "The faster game leaves room for the slower one, so neither stutters.", &m_EvenFrames);

            static constexpr const char* c_Limits[] = { "None", "60", "72", "90", "120", "144" };
            static_assert(std::size(c_Limits) == std::size(c_FrameLimits));
            s_Changed |= Kit::Choice("Frame rate limit", "In missions and menus. Loading is never held back.", &m_FrameLimit, c_Limits, static_cast<int>(std::size(c_Limits)));
            Kit::Rule();

            s_Changed |= Kit::Switch("Copy my join code by itself", "When you host.", &m_AutoCopyCode);
            s_Changed |= Kit::Switch("Hide codes and addresses", "For streaming.", &m_Streamer);
            Kit::Rule();
            Kit::BeginRow("Co-op server", "Hands out join codes. Empty: direct connections only.", Kit::S(230.f));
            ImGui::SetNextItemWidth(Kit::S(230.f));
            ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(Kit::S(10.f), std::floor((Kit::S(28.f) - ImGui::GetFontSize()) * 0.5f)));
            s_Changed |= ImGui::InputText("##Relay", m_RelayBuffer, sizeof(m_RelayBuffer), m_Streamer ? ImGuiInputTextFlags_Password : 0);
            ImGui::PopStyleVar();
            Kit::EndRow();
            Kit::BeginRow("UDP port", "For direct connections.", Kit::S(110.f));
            ImGui::SetNextItemWidth(Kit::S(110.f));
            ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(Kit::S(10.f), std::floor((Kit::S(28.f) - ImGui::GetFontSize()) * 0.5f)));
            s_Changed |= ImGui::InputInt("##Port", &m_Port, 0, 0);
            ImGui::PopStyleVar();
            Kit::EndRow();
            m_Port = std::clamp(m_Port, 1024, 65535);
            break;
        }

        default: {
            static constexpr const char* c_Levels[] = { "Errors", "Warnings", "Normal", "Detailed", "Everything" };

            if (Kit::Choice("How much is written", "Detailed helps to find a bug. Everything makes a very large file.", &m_LogLevel, c_Levels, 5)) {
                CoopLog::SetLevel(static_cast<coop::LogLevel>(m_LogLevel));
                CoopLog::Fmt(coop::LogLevel::Info, "log", "log level now %s", coop::LogLevelName(static_cast<coop::LogLevel>(m_LogLevel)));
                s_Changed = true;
            }

            if (Kit::Switch("Write IP addresses", "Off: they are shortened, so the log is safe to post.", &m_LogAddresses)) {
                CoopLog::SetShowAddresses(m_LogAddresses);
                s_Changed = true;
            }

            Kit::Gap(4.f);
            Kit::Caption("The log is mods\\HitmanCoop.log, the last session's HitmanCoop-previous.log. In split-screen: mods\\splitscreen-logs.");
            break;
        }
    }

    Kit::EndCard();
    ImGui::EndChild();

    if (s_Changed) {
        ApplySettings();
        SaveSettings();
    }
}

void HitmanCoop::DrawHotkeysTab() {
    // Waiting for a key for one of them.
    bool s_Changed = false;

    if (m_Capturing >= 0) {
        Hotkeys::Bind s_Bind;
        bool s_Cancelled = false;

        if (Hotkeys::Capture(s_Bind, s_Cancelled)) {
            if (!s_Cancelled)
                Hotkeys::Set(static_cast<Hotkeys::Action>(m_Capturing), s_Bind);

            m_Capturing = -1;
            s_Changed = true;
        }
    }

    // The same key for two actions: both are shown in red.
    std::array<bool, Hotkeys::c_Count> s_Clash {};

    for (int i = 0; i < Hotkeys::c_Count; ++i)
        for (int j = i + 1; j < Hotkeys::c_Count; ++j)
            if (const auto s_A = Hotkeys::Get(static_cast<Hotkeys::Action>(i)); s_A.vk != 0 && s_A == Hotkeys::Get(static_cast<Hotkeys::Action>(j)))
                s_Clash[i] = s_Clash[j] = true;

    Kit::BeginCard("##KeysTop");
    s_Changed |= Kit::Switch("Keys work in the mission", "Click a key below to change it. Hold Ctrl, Shift or Alt for a combination, Esc cancels. Number pad keys need Num Lock.", &m_Hotkeys);
    Kit::EndCard();
    Kit::Gap(c_Between);

    // The groups in two columns, each a card.
    const float s_Avail = ImGui::GetContentRegionAvail().x, s_Between = Kit::S(c_Between);
    const bool s_Beside = s_Avail >= Kit::S(700.f);
    const float s_W = s_Beside ? std::floor((s_Avail - s_Between) * 0.5f) : s_Avail;
    const auto Card = [&](int p_From, int p_To) {
        ImGui::PushID(p_From);
        Kit::BeginCard("##Group", s_W);
        Kit::Heading(Hotkeys::Describe(static_cast<Hotkeys::Action>(p_From)).group);

        for (int i = p_From; i < p_To; ++i) {
            const auto s_Action = static_cast<Hotkeys::Action>(i);
            const auto& s_Info = Hotkeys::Describe(s_Action);
            const std::string s_Name = Hotkeys::Words(s_Action);
            const std::string s_Key = m_Capturing == i ? std::string("Press a key") : s_Name.empty() ? std::string("Not set") : s_Name;
            std::string s_Label = s_Info.name;

            // A quick message's row shows its words.
            if (s_Action >= Hotkeys::Action::Quick1 && s_Action <= Hotkeys::Action::Quick8) {
                const int s_Index = i - static_cast<int>(Hotkeys::Action::Quick1);
                s_Label = m_QuickBuffers[s_Index][0] ? m_QuickBuffers[s_Index] : c_DefaultQuickMessages[s_Index];
            }

            const float s_CapW = std::max(Kit::TextWidth(Kit::Weight::Medium, 0.86f, s_Key.c_str()) + Kit::S(16.f), Kit::S(28.f));
            const float s_Small = Kit::S(26.f);
            ImGui::PushID(i);
            Kit::BeginRow(s_Label.c_str(), nullptr, s_CapW + s_Small + Kit::S(4.f));
            const ImVec2 s_At = ImGui::GetCursorScreenPos();
            ImGui::SetCursorScreenPos(ImVec2(s_At.x, s_At.y + Kit::S(2.f)));
            Kit::KeyCap(s_Key.c_str(), s_Clash[i] || m_Capturing == i);
            ImGui::SetCursorScreenPos(ImVec2(s_At.x, s_At.y));

            if (ImGui::InvisibleButton("##change", ImVec2(s_CapW, Kit::S(28.f)))) {
                m_Capturing = i;
                Hotkeys::BeginCapture();
            }

            if (ImGui::IsItemHovered()) {
                ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
                ImGui::SetTooltip("%s", s_Clash[i] ? "Used twice. Click to change it" : "Click to change it");
            }

            // Back to the standard key; from there, to none.
            Hotkeys::Bind s_Standard;
            Hotkeys::Parse(s_Info.fallback, s_Standard);
            const bool s_IsStandard = Hotkeys::Get(s_Action) == s_Standard;
            ImGui::SetCursorScreenPos(ImVec2(s_At.x + s_CapW + Kit::S(4.f), s_At.y + Kit::S(1.f)));

            if (!(s_IsStandard && s_Name.empty())) {
                if (Kit::Button(s_IsStandard ? ICON_MD_CLOSE "##clear" : ICON_MD_RESTART_ALT "##standard", Kit::Style::Ghost, s_Small, s_Small)) {
                    Hotkeys::Set(s_Action, s_IsStandard ? Hotkeys::Bind {} : s_Standard);
                    s_Changed = true;
                }

                if (ImGui::IsItemHovered())
                    ImGui::SetTooltip("%s", s_IsStandard ? "No key for this" : "Back to the standard key");
            }

            Kit::EndRow();
            ImGui::PopID();
        }

        Kit::EndCard();
        ImGui::PopID();
    };

    // Where each group starts; the split that leaves both columns about as long.
    std::vector<int> s_Starts;

    for (int i = 0; i < Hotkeys::c_Count; ++i)
        if (i == 0 || std::strcmp(Hotkeys::Describe(static_cast<Hotkeys::Action>(i)).group, Hotkeys::Describe(static_cast<Hotkeys::Action>(i - 1)).group) != 0)
            s_Starts.push_back(i);

    s_Starts.push_back(Hotkeys::c_Count);
    size_t s_Split = s_Starts.size() - 1;

    if (s_Beside)
        for (size_t i = 1; i + 1 < s_Starts.size(); ++i)
            if (std::abs(s_Starts[i] * 2 - Hotkeys::c_Count) < std::abs((s_Split == s_Starts.size() - 1 ? 0 : s_Starts[s_Split]) * 2 - Hotkeys::c_Count))
                s_Split = i;

    ImGui::BeginGroup();

    for (size_t i = 0; i < s_Split; ++i) {
        if (i > 0)
            Kit::Gap(c_Between);

        Card(s_Starts[i], s_Starts[i + 1]);
    }

    ImGui::EndGroup();

    if (s_Split < s_Starts.size() - 1) {
        ImGui::SameLine(0.f, s_Between);
        ImGui::BeginGroup();

        for (size_t i = s_Split; i + 1 < s_Starts.size(); ++i) {
            if (i > s_Split)
                Kit::Gap(c_Between);

            Card(s_Starts[i], s_Starts[i + 1]);
        }

        ImGui::EndGroup();
    }

    Kit::Gap(c_Between);

    if (Kit::Button(ICON_MD_RESTART_ALT " All keys back to standard", Kit::Style::Secondary)) {
        Hotkeys::ResetAll();
        m_Capturing = -1;
        s_Changed = true;
    }

    if (s_Changed) {
        ApplySettings();
        SaveSettings();
    }
}

void HitmanCoop::DrawAboutTab(const coop::SessionStatus& p_Status) {
    const float s_Avail = ImGui::GetContentRegionAvail().x, s_Between = Kit::S(c_Between);
    const bool s_Beside = s_Avail >= Kit::S(700.f);
    const float s_Left = s_Beside ? std::floor((s_Avail - s_Between) * 0.5f) : s_Avail;

    ImGui::BeginGroup();
    Kit::BeginCard("##How", s_Left);
    Kit::Heading("How to play");
    {
        const std::string s_Steps[] = {
            "One player clicks Host and gives the other the join code, or invites them on Steam.",
            "The other clicks Join. Both of you need HITMAN Co-op " + std::string(c_ModVersion) + ".",
            "Start a mission at the same location, one you both own. The joiner is taken into the host's mission.",
            "Mark things with " + Hotkeys::Words(Hotkeys::Action::Mark) + ". Chat under Chat, or with the number pad. Every key is under Keys.",
        };

        for (size_t i = 0; i < std::size(s_Steps); ++i) {
            Kit::Line(ImGui::GetWindowDrawList(), Kit::Weight::Bold, 1.f, ImGui::GetCursorScreenPos(), Kit::Col(Kit::c_Muted), std::to_string(i + 1));
            ImGui::Indent(Kit::S(22.f));
            Kit::Text("%s", s_Steps[i].c_str());
            ImGui::Unindent(Kit::S(22.f));
            Kit::Gap(7.f);
        }
    }
    Kit::EndCard();
    Kit::Gap(c_Between);

    Kit::BeginCard("##Report", s_Left);
    Kit::Heading("Something went wrong?");
    Kit::Caption("A bug report is one zip with the logs, any crash report and your settings. Send it from both players.");
    Kit::Gap(6.f);

    if (Kit::Button(ICON_MD_ARCHIVE " Save a bug report", Kit::Style::Primary))
        SaveBugReport(Diagnostics(p_Status));

    ImGui::SameLine();

    if (Kit::Button("Copy diagnostics", Kit::Style::Ghost))
        ImGui::SetClipboardText(Diagnostics(p_Status).c_str());

    if (const std::string s_Report = BugReportResult(); !s_Report.empty())
        Kit::Text("%s", s_Report.c_str());

    Kit::EndCard();
    ImGui::EndGroup();

    if (s_Beside)
        ImGui::SameLine(0.f, s_Between);
    else
        Kit::Gap(c_Between);

    const float s_Right = s_Beside ? s_Avail - s_Between - s_Left : s_Avail;
    ImGui::BeginGroup();
    Kit::BeginCard("##Updates", s_Right);
    Kit::Heading("Updates");

    if (Kit::Switch("Update by itself", "Looks on GitHub when the game starts. A new version starts with the next one.", &m_AutoUpdate))
        SaveSettings();

    {
        const Updater::Status s_Update = m_Updater.Get();
        const std::string s_Text = s_Update.state == Updater::State::Checking ? "Looking for a new version..." :
            s_Update.state == Updater::State::UpToDate ? "You have the latest version." :
            s_Update.state == Updater::State::Staged ? "Version " + s_Update.version + " is downloaded. It starts the next time you start the game." :
            s_Update.state == Updater::State::Failed ? "Couldn't look for a new version this time." : "";

        if (!s_Text.empty())
            Kit::Caption("%s", s_Text.c_str());
    }

    {
        std::string s_Notes;

        {
            std::lock_guard s_Lock(m_StatusMutex);
            s_Notes = m_WhatsNew;
        }

        if (!s_Notes.empty()) {
            Kit::Gap(4.f);
            Kit::Heading(("New in " + std::string(c_ModVersion)).c_str());
            Kit::Text("%s", s_Notes.c_str());
        }
    }

    Kit::EndCard();
    Kit::Gap(c_Between);
    Kit::BeginCard("##About", s_Right);
    Kit::Heading(("HITMAN Co-op " + std::string(c_ModVersion)).c_str());
    Kit::Text("Made by %s.", c_Author);
    Kit::Caption("A fan-made co-op mod for two players. IO Interactive doesn't make, endorse or support it. Use it at your own risk.");
    Kit::Caption("Game %s, build for %s, protocol %u. Game patches: %s.", m_GameVersion.c_str(), c_GameTarget, coop::kProtocolVersion, CrashGuards::Report().c_str());
    Kit::EndCard();
    ImGui::EndGroup();
}

// Everything a bug report needs, for the clipboard (no addresses: it may be posted publicly).
std::string HitmanCoop::Diagnostics(const coop::SessionStatus& p_Status) {
    std::ostringstream s_Out;
    s_Out << "HITMAN Co-op " << c_ModVersion << " (protocol " << coop::kProtocolVersion << "), game " << m_GameVersion << ", build for game " << c_GameTarget << ".x\n";
    s_Out << "Game patches: " << CrashGuards::Report() << "\n";
    s_Out << "Pause control: " << (GamePause::Available() ? "found" : "not found") << "\n";
    s_Out << "Online: " << OnlineWatch::Describe() << "\n";
    {
        std::lock_guard s_Lock(m_StatusMutex);
        s_Out << "Tailscale: " << (m_TailscaleAddress.empty() ? "not connected" : "connected") << "\n";
    }
    s_Out << "Session: " << coop::SessionStateName(p_Status.state) << (p_Status.role == coop::SessionRole::Host ? " (host)" :
        p_Status.role == coop::SessionRole::Client ? " (client)" : "") << ", synced " << (p_Status.synced ? "yes" : "no") << "\n";
    s_Out << "Partner: mod " << p_Status.peerModVersion << ", game " << p_Status.peerGameVersion << "\n";

    {
        std::lock_guard s_Lock(m_StatusMutex);
        s_Out << "Partner's 47: " << (m_StandInText.empty() ? "-" : m_StandInText) << "\n";
        s_Out << "Items: " << (m_ItemText.empty() ? "-" : m_ItemText) << "\n";
    }

    char s_Line[256];
    std::snprintf(s_Line, sizeof(s_Line), "Link: ping %.0f ms, jitter %.0f ms, loss %.1f%%, sending %.0f kbit/s, playback delay %.0f ms, resends %llu%s\n",
        p_Status.stats.rttMs, p_Status.stats.jitterMs, p_Status.stats.lossPercent, p_Status.sendKbps, p_Status.playbackDelayMs,
        static_cast<unsigned long long>(p_Status.stats.resends), p_Status.congested ? ", congested" : "");
    s_Out << s_Line;
    std::snprintf(s_Line, sizeof(s_Line), "NPCs: %zu tracked, %zu puppets, %zu run by the client; mod cost %.2f ms a frame%s\n", p_Status.npcsTracked,
        p_Status.npcsPuppeted, p_Status.npcsOwnedByClient, static_cast<double>(m_ModCostMs.load()), m_SlowMode ? " (slow frames: less NPC work)" : "");
    s_Out << s_Line;

    if (p_Status.npcCheck.at > 0.0) {
        const auto& c = p_Status.npcCheck;
        std::snprintf(s_Line, sizeof(s_Line), "Sync check: %zu NPCs in both games, %zu same place, %zu 1-5 m, %zu over 5 m, %zu only theirs, %zu only ours, %zu alive/down differ\n",
            c.compared, c.same, c.fewMetres, c.outOfPlace, c.onlyTheirs, c.onlyOurs, c.lifeDiffers);
        s_Out << s_Line;

        if (!c.worst.empty())
            s_Out << "  worst: " << c.worst << "\n";
    }

    {
        // The newer machinery, each in a line: what it found in this mission and what it did.
        const PoseHook::PinStats s_Pins = PoseHook::TakePinStats();
        char s_Line[320];
        std::snprintf(s_Line, sizeof(s_Line), "Pose pins: %s, %u NPCs pinned, world matrix %s, %u poses put right since the last look (up to %.0f deg), %u unusable\n",
            PoseHook::PinsOn() ? "on" : "off", s_Pins.pinned, s_Pins.layout == 1 ? "4x4" : s_Pins.layout == 2 ? "4x3" : "not seen yet", s_Pins.corrected,
            s_Pins.maxAngle, s_Pins.unusable);
        s_Out << s_Line;
        s_Out << "Script sync: " << WorldScript::Describe() << "\n";
        s_Out << "NPC ids: " << m_World.DescribeNpcIds() << "\n";
        s_Out << "Game files: " << GameTweaks::State() << "\n";
        std::snprintf(s_Line, sizeof(s_Line), "Flight recorder: %zu entries over %.0f s; crash reports name %zu of the mod's functions, %d faults caught, restart guard 4 stepped in %u times\n",
            BlackBox::Count(), BlackBox::Span(), CrashTrace::SymbolCount(), CrashTrace::CaughtFaults(), CrashGuards::EmptySlots());
        s_Out << s_Line;
    }

    s_Out << "Log level: " << coop::LogLevelName(CoopLog::Level()) << "\n";
    s_Out << "Recent notifications:\n";

    const auto s_History = m_World.CopyHistory();

    for (size_t i = s_History.size() > 20 ? s_History.size() - 20 : 0; i < s_History.size(); ++i)
        s_Out << "  " << s_History[i].text << "\n";

    return s_Out.str();
}

void HitmanCoop::DrawWindow(const coop::SessionStatus& p_Status, bool p_InMission, const std::optional<coop::RelayState>& p_Relay) {
    const ImGuiViewport* s_View = ImGui::GetMainViewport();
    Kit::SetScale(m_WindowScale);

    // As big as what is in it wants, never bigger than the screen. Again whenever the text size or the screen changes.
    const ImVec2 s_Size(std::min(Kit::S(1080.f), s_View->Size.x - 24.f), std::min(Kit::S(690.f), s_View->Size.y - 20.f));
    const bool s_Resized = std::fabs(s_Size.x - m_WindowSize.x) > 1.f || std::fabs(s_Size.y - m_WindowSize.y) > 1.f;
    m_WindowSize = s_Size;
    ImGui::SetNextWindowSize(s_Size, ImGuiCond_Always);
    ImGui::SetNextWindowPos(ImVec2(s_View->Pos.x + s_View->Size.x * 0.5f, s_View->Pos.y + s_View->Size.y * 0.5f), s_Resized ? ImGuiCond_Always : ImGuiCond_FirstUseEver,
        ImVec2(0.5f, 0.5f));
    Kit::PushTheme();
    Kit::PushFont(Kit::Weight::Regular, 1.f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.f, 0.f));
    const bool s_Open = ImGui::Begin("HITMAN Co-op###HitmanCoopWindow", &m_ShowWindow, ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoTitleBar |
        ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::PopStyleVar();

    if (s_Open) {
        // Back on screen if it was dragged off it.
        const ImVec2 s_Pos = ImGui::GetWindowPos();
        const ImVec2 s_Clamped(std::clamp(s_Pos.x, s_View->Pos.x, std::max(s_View->Pos.x, s_View->Pos.x + s_View->Size.x - s_Size.x)),
            std::clamp(s_Pos.y, s_View->Pos.y, std::max(s_View->Pos.y, s_View->Pos.y + s_View->Size.y - s_Size.y)));

        if (s_Clamped.x != s_Pos.x || s_Clamped.y != s_Pos.y)
            ImGui::SetWindowPos(s_Clamped);

        ImDrawList* s_List = ImGui::GetWindowDrawList();
        const float s_BarH = Kit::S(56.f), s_Mid = s_Pos.y + s_BarH * 0.5f, s_Pad = Kit::S(18.f);

        // ---- The bar: whose menu this is, the pages, where things stand, close.
        s_List->AddRectFilled(s_Pos, ImVec2(s_Pos.x + s_Size.x, s_Pos.y + s_BarH), Kit::Col(Kit::c_Bar), Kit::S(12.f), ImDrawFlags_RoundCornersTop);
        s_List->AddRectFilled(ImVec2(s_Pos.x + s_Pad, s_Mid - Kit::S(9.f)), ImVec2(s_Pos.x + s_Pad + Kit::S(4.f), s_Mid + Kit::S(9.f)), Kit::Col(Kit::c_Red), Kit::S(2.f));
        Kit::Line(s_List, Kit::Weight::Black, 1.1f, ImVec2(s_Pos.x + s_Pad + Kit::S(12.f), s_Mid - Kit::FontPx(1.1f) * 0.5f), Kit::Col(Kit::c_Paper), "Co-op");

        const size_t s_Unread = m_World.PartnerChatCount() - std::min(m_ChatSeen, m_World.PartnerChatCount());
        static constexpr const char* c_Icons[] = { ICON_MD_HOME, ICON_MD_CHAT, ICON_MD_ASSIGNMENT, ICON_MD_TUNE, ICON_MD_KEYBOARD, ICON_MD_HELP };
        ImVec4 s_Colour;
        std::string s_Text;
        StatusLine(p_Status, p_InMission, s_Colour, s_Text);
        const float s_StatusW = std::min(Kit::TextWidth(Kit::Weight::Medium, 0.9f, s_Text.c_str()), Kit::S(240.f));
        const float s_CloseW = Kit::S(36.f);
        const float s_TabsX = s_Pos.x + s_Pad + Kit::S(12.f) + Kit::TextWidth(Kit::Weight::Black, 1.1f, "Co-op") + Kit::S(20.f);
        float s_TabsW = 0.f;

        for (int i = 0; i < 6; ++i)
            s_TabsW += Kit::TextWidth(Kit::Weight::Bold, 0.97f, PageOf(i).c_str()) + Kit::S(52.f);

        // Only the icons when the names don't fit.
        const bool s_Short = s_TabsX + s_TabsW + s_StatusW + s_CloseW + Kit::S(50.f) > s_Pos.x + s_Size.x;
        ImGui::SetCursorScreenPos(ImVec2(s_TabsX, s_Pos.y));

        for (int i = 0; i < 6; ++i) {
            if (i > 0)
                ImGui::SameLine(0.f, Kit::S(2.f));

            if (Kit::Tab(c_Icons[i], PageOf(i).c_str(), m_Page == i, i == 1 ? static_cast<int>(s_Unread) : 0, s_BarH, s_Short) && m_Page != i) {
                m_Page = i;
                SaveSettings(); // the window reopens on this page
            }
        }

        const float s_StatusX = s_Pos.x + s_Size.x - s_CloseW - Kit::S(18.f) - s_StatusW;
        s_List->AddCircleFilled(ImVec2(s_StatusX - Kit::S(11.f), s_Mid), Kit::S(4.f), Kit::Col(s_Colour), 16);
        Kit::Line(s_List, Kit::Weight::Medium, 0.9f, ImVec2(s_StatusX, s_Mid - Kit::FontPx(0.9f) * 0.5f), Kit::Col(Kit::c_Muted), s_Text, s_StatusW + 1.f);
        ImGui::SetCursorScreenPos(ImVec2(s_Pos.x + s_Size.x - s_CloseW - Kit::S(8.f), s_Mid - s_CloseW * 0.5f));

        if (Kit::Button(ICON_MD_CLOSE "##Close", Kit::Style::Ghost, s_CloseW, s_CloseW))
            m_ShowWindow = false;

        // ---- The page.
        ImGui::SetCursorScreenPos(ImVec2(s_Pos.x, s_Pos.y + s_BarH));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(Kit::S(16.f), Kit::S(16.f)));
        ImGui::PushID(m_Page); // (each page keeps its own place when scrolled)
        ImGui::BeginChild("##Page", ImVec2(0.f, 0.f), ImGuiChildFlags_AlwaysUseWindowPadding);
        ImGui::PopStyleVar();
        DrawHeader(p_Status);

        switch (m_Page) {
            case 1: DrawChatTab(p_Status); break;
            case 2: DrawMissionTab(p_Status); break;
            case 3: DrawSettingsTab(); break;
            case 4: DrawHotkeysTab(); break;
            case 5: DrawAboutTab(p_Status); break;
            default: DrawHome(p_Status, p_InMission, p_Relay); break;
        }

        ImGui::EndChild();
        ImGui::PopID();
    }

    ImGui::End();
    Kit::PopFont();
    Kit::PopTheme();
    Kit::SetScale(1.f);
}

void HitmanCoop::OnDrawUI(bool p_HasFocus) {
    if (!m_UiTraced) {
        m_UiTraced = true;
        m_Test.Trace("first UI frame");
    }

    Kit::BeginFrame();
    Kit::SetScale(1.f);
    Kit::SetGood(Colours(m_ColourBlind).good);
    m_ViewWidth = ImGui::GetMainViewport()->Size.x;
    m_ViewHeight = ImGui::GetMainViewport()->Size.y;
    m_WantText = ImGui::GetIO().WantTextInput;
    m_OverlayOpen = p_HasFocus;

    // The game thread's asks: display toggles from hotkeys, and a save of the co-op record.
    if (m_ToggleHudAsked.exchange(false)) {
        m_ShowHud = !m_ShowHud;
        SaveSettings();
    }

    if (m_ToggleRadarAsked.exchange(false)) {
        m_ShowRadar = !m_ShowRadar;
        SaveSettings();
    }

    if (m_SaveRequested.exchange(false))
        SaveSettings();

    WriteSettings();

    // The window's own key: opens it with the mouse free (the mod loader's UI focus), closes it and
    // hands the game its input back. Closing it any other way gives the focus back too.
    if (m_OpenWindowAsked.exchange(false)) {
        const bool s_Showing = m_ShowWindow && p_HasFocus;
        m_ShowWindow = !s_Showing;

        if (m_ShowWindow && !p_HasFocus) {
            SDK()->RequestUIFocus();
            m_WindowTookFocus = true;
        }
    }

    if (m_WindowTookFocus && !m_ShowWindow) {
        SDK()->ReleaseUIFocus();
        m_WindowTookFocus = false;
    }

    // A key being bound stops waiting once the window is closed.
    if (!p_HasFocus || !m_ShowWindow)
        m_Capturing = -1;

    coop::SessionStatus s_Status;
    bool s_InMission;
    std::optional<coop::RelayState> s_Relay;
    SdkWorld::Overlay s_Overlay;
    bool s_Reconnecting;

    {
        std::lock_guard s_Lock(m_StatusMutex);
        s_Status = m_Status;
        s_InMission = m_InMission;
        s_Relay = m_RelayStatus;
        s_Overlay = m_Overlay;
        s_Reconnecting = m_OverlayReconnecting;
    }

    DrawOverlay(s_Overlay, s_Status);
    DrawCompass(s_Overlay, s_Status);
    DrawHud(s_Status, s_InMission, s_Overlay, s_Reconnecting);
    DrawRadar(s_Overlay, s_Status, m_HudBottom);
    DrawPauseScreen(s_Status);
    DrawCountdown();
    DrawSummary();
    DrawWhatsNew();
    DrawToasts();

    // The ping, twice a second, for the graph in Connection details.
    if (const double s_Now = Now(); s_Status.state == coop::SessionState::Connected && s_Now - m_PingSampleAt > 0.5) {
        m_PingSampleAt = s_Now;
        m_PingHistory.push_back(static_cast<float>(s_Status.stats.pingMs));

        if (m_PingHistory.size() > 120)
            m_PingHistory.pop_front();
    }

    if (p_HasFocus && m_ShowWindow)
        DrawWindow(s_Status, s_InMission, s_Relay);
}
