// The HITMAN Co-op look (see UiKit.h).
#include "UiKit.h"

#include <IModSDK.h>

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>

#include "IconsMaterialDesign.h"

namespace Kit {
namespace {
    float g_Scale = 1.f;
    float g_Body = 16.f;   // pixels
    float g_Factor = 1.f;  // what the mod loader multiplies text sizes by
    ImGuiStyle g_Saved;
    bool g_Pushed = false;
    ImVec4 g_Good = c_Good;

    // Where the middle of an icon is, in its own size: the loader moves them down to sit beside words of the same size.
    constexpr float c_IconMid = 0.5f;

    // An open settings row (BeginRow).
    ImVec2 g_RowEnd;

    std::string Visible(const char* p_Label) {
        const char* s_Hash = std::strstr(p_Label, "##");
        return s_Hash ? std::string(p_Label, s_Hash) : std::string(p_Label);
    }

    int CharLength(unsigned char p_Lead) {
        return p_Lead < 0x80 ? 1 : (p_Lead >> 5) == 0x6 ? 2 : (p_Lead >> 4) == 0xE ? 3 : (p_Lead >> 3) == 0x1E ? 4 : 1;
    }

    // Icons are letters of the same font from U+E000 up. A label that starts with one is drawn in two
    // parts, the icon a little bigger.
    size_t IconLength(const std::string& p_Text) {
        const auto s_Lead = p_Text.empty() ? 0 : static_cast<unsigned char>(p_Text[0]);
        return s_Lead == 0xEE || s_Lead == 0xEF ? 3 : 0;
    }

    struct Label {
        std::string icon, words;
        float iconSize = 0.f, size = 0.f, gap = 0.f, width = 0.f;
        ImFont* font = nullptr;
    };

    Label Measure(const std::string& p_Text, Weight p_Weight, float p_Size) {
        Label l;
        const size_t s_Icon = IconLength(p_Text);
        l.icon = p_Text.substr(0, s_Icon);
        size_t s_From = s_Icon;

        while (s_Icon && s_From < p_Text.size() && p_Text[s_From] == ' ')
            ++s_From;

        l.words = p_Text.substr(s_From);
        l.font = Font(p_Weight);
        l.size = FontPx(p_Size);
        l.iconSize = l.size * 1.16f;
        l.gap = !l.icon.empty() && !l.words.empty() ? l.size * 0.45f : 0.f;
        l.width = (l.icon.empty() ? 0.f : l.font->CalcTextSizeA(l.iconSize, FLT_MAX, 0.f, l.icon.c_str()).x) + l.gap +
            (l.words.empty() ? 0.f : l.font->CalcTextSizeA(l.size, FLT_MAX, 0.f, l.words.c_str()).x);
        return l;
    }

    // Its middle at p_MidY.
    void Draw(ImDrawList* p_List, const Label& l, float p_X, float p_MidY, ImU32 p_Colour, ImU32 p_IconColour) {
        if (!l.icon.empty()) {
            p_List->AddText(l.font, l.iconSize, ImVec2(p_X, p_MidY - l.iconSize * c_IconMid), p_IconColour, l.icon.c_str());
            p_X += l.font->CalcTextSizeA(l.iconSize, FLT_MAX, 0.f, l.icon.c_str()).x + l.gap;
        }

        if (!l.words.empty())
            p_List->AddText(l.font, l.size, ImVec2(p_X, p_MidY - l.size * 0.5f), p_Colour, l.words.c_str());
    }

    // An invisible button the size of what is about to be drawn: clicked, and its state.
    struct Hit {
        bool clicked = false, hovered = false, held = false;
        ImVec2 min, max;
    };

    Hit Press(const char* p_Id, ImVec2 p_Size, bool p_Enabled) {
        Hit h;
        h.clicked = ImGui::InvisibleButton(p_Id, ImVec2(std::max(1.f, p_Size.x), std::max(1.f, p_Size.y))) && p_Enabled;
        h.hovered = p_Enabled && ImGui::IsItemHovered();
        h.held = p_Enabled && ImGui::IsItemActive();
        h.min = ImGui::GetItemRectMin();
        h.max = ImGui::GetItemRectMax();

        if (h.hovered)
            ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);

        return h;
    }

    float RowHeight(const char* p_Hint) { return p_Hint && *p_Hint ? S(47.f) : S(31.f); }

    // A settings row's words. Returns its height; the row's rectangle from the cursor.
    void RowWords(ImVec2 p_At, float p_Height, float p_Width, const char* p_Label, const char* p_Hint, float p_Alpha) {
        ImDrawList* s_List = ImGui::GetWindowDrawList();
        const std::string s_Label = Visible(p_Label);

        if (p_Hint && *p_Hint) {
            Line(s_List, Weight::Medium, 0.97f, ImVec2(p_At.x, p_At.y + p_Height * 0.5f - FontPx(0.97f) * 1.03f), Col(c_Paper, p_Alpha), s_Label, p_Width);
            Line(s_List, Weight::Regular, 0.84f, ImVec2(p_At.x, p_At.y + p_Height * 0.5f + S(2.5f)), Col(c_Muted, p_Alpha), p_Hint, p_Width);
        }
        else
            Line(s_List, Weight::Medium, 0.97f, ImVec2(p_At.x, p_At.y + (p_Height - FontPx(0.97f)) * 0.5f), Col(c_Paper, p_Alpha), s_Label, p_Width);
    }

    // A small square button with an icon in the middle; for steppers.
    bool Small(const char* p_Id, const char* p_Icon, ImVec2 p_At, float p_Size, bool p_Enabled) {
        ImGui::SetCursorScreenPos(p_At);
        const Hit h = Press(p_Id, ImVec2(p_Size, p_Size), p_Enabled);
        ImDrawList* s_List = ImGui::GetWindowDrawList();
        s_List->AddRectFilled(h.min, h.max, Col(h.hovered ? c_RaisedHi : c_Raised, p_Enabled ? 1.f : 0.45f), S(6.f));
        const Label l = Measure(p_Icon, Weight::Regular, 0.95f);
        Draw(s_List, l, (h.min.x + h.max.x - l.width) * 0.5f, (h.min.y + h.max.y) * 0.5f, Col(c_Paper), Col(c_Paper, p_Enabled ? 1.f : 0.35f));
        return h.clicked;
    }

    // [-] value [+] (or < word >) at the end of a row: -1, 0 or 1.
    int Steps(const char* p_Label, const char* p_Hint, const std::string& p_Value, float p_ValueWidth, bool p_Less, bool p_More, const char* p_IconLess, const char* p_IconMore) {
        const float s_Btn = S(28.f);
        BeginRow(p_Label, p_Hint, s_Btn * 2.f + p_ValueWidth);
        const ImVec2 s_At = ImGui::GetCursorScreenPos();
        ImGui::PushID(p_Label);
        int s_Step = 0;

        if (Small("##less", p_IconLess, s_At, s_Btn, p_Less))
            s_Step = -1;

        const float s_W = TextWidth(Weight::Medium, 0.95f, p_Value.c_str());
        Line(ImGui::GetWindowDrawList(), Weight::Medium, 0.95f, ImVec2(s_At.x + s_Btn + (p_ValueWidth - s_W) * 0.5f, s_At.y + (s_Btn - FontPx(0.95f)) * 0.5f), Col(c_Paper), p_Value);

        if (Small("##more", p_IconMore, ImVec2(s_At.x + s_Btn + p_ValueWidth, s_At.y), s_Btn, p_More))
            s_Step = 1;

        ImGui::PopID();
        EndRow();
        return s_Step;
    }
}

ImU32 Col(const ImVec4& p_Colour, float p_Alpha) {
    return ImGui::ColorConvertFloat4ToU32(ImVec4(p_Colour.x, p_Colour.y, p_Colour.z, p_Colour.w * std::clamp(p_Alpha, 0.f, 1.f)));
}

void BeginFrame() {
    // 16 pixels in half of a 1440p screen, 20 on a 1080p one, 24 on a 1440p one; never under 15. A tall narrow
    // half (side by side) goes by its width.
    const ImVec2 s_Size = ImGui::GetMainViewport()->Size;
    g_Body = std::clamp(std::floor(std::min(8.f + s_Size.y / 90.f, 8.f + s_Size.x / 110.f) + 0.5f), 15.f, 30.f);

    // What a font asked for at 100 comes out at (looked at again when the window's size changes).
    static ImVec2 s_Was(-1.f, -1.f);
    static int s_Looks = 0;

    if (s_Size.x != s_Was.x || s_Size.y != s_Was.y)
        s_Looks = 0;

    s_Was = s_Size;

    if (s_Looks < 5) {
        ++s_Looks;
        ImGui::PushFont(Font(Weight::Regular), 100.f);
        const float s_Got = ImGui::GetFontSize();
        ImGui::PopFont();
        g_Factor = s_Got > 5.f && s_Got < 1000.f ? s_Got / 100.f : 1.f;
    }
}

float Body() { return g_Body; }
void SetScale(float p_Scale) { g_Scale = std::clamp(p_Scale, 0.5f, 3.f); }
float Scale() { return g_Scale; }
float S(float p_Points) { return std::floor(p_Points * g_Scale * g_Body / 16.f + 0.5f); }
float FontPx(float p_Size) { return std::max(8.f, std::floor(g_Body * g_Scale * p_Size + 0.5f)); }
void SetGood(const ImVec4& p_Colour) { g_Good = p_Colour; }

ImFont* Font(Weight p_Weight) {
    switch (p_Weight) {
        case Weight::Light: return SDK()->GetImGuiLightFont();
        case Weight::Medium: return SDK()->GetImGuiMediumFont();
        case Weight::Bold: return SDK()->GetImGuiBoldFont();
        case Weight::Black: return SDK()->GetImGuiBlackFont();
        default: return SDK()->GetImGuiRegularFont();
    }
}

void PushFont(Weight p_Weight, float p_Size) { ImGui::PushFont(Font(p_Weight), FontPx(p_Size) / g_Factor); }
void PopFont() { ImGui::PopFont(); }

void PushTheme() {
    // Set on the style itself and put back after (PushStyleVar checks each value's type against a
    // table that this ImGui build's header doesn't match for every entry: one push was refused and
    // the pops then ran past the end).
    ImGuiStyle& s_Style = ImGui::GetStyle();
    g_Saved = s_Style;
    g_Pushed = true;
    s_Style.Alpha = 1.f; // (0.3 while the menu is closed: what is shown over the game was that faint)
    s_Style.WindowRounding = S(12.f);
    s_Style.ChildRounding = S(10.f);
    s_Style.FrameRounding = S(7.f);
    s_Style.PopupRounding = S(8.f);
    s_Style.ScrollbarRounding = s_Style.GrabRounding = S(4.f);
    s_Style.WindowBorderSize = s_Style.ChildBorderSize = s_Style.FrameBorderSize = 0.f;
    s_Style.PopupBorderSize = 1.f;
    s_Style.WindowPadding = ImVec2(S(12.f), S(10.f));
    s_Style.FramePadding = ImVec2(S(11.f), S(7.f));
    s_Style.ItemSpacing = ImVec2(S(8.f), S(4.f));
    s_Style.ItemInnerSpacing = ImVec2(S(8.f), S(6.f));
    s_Style.CellPadding = ImVec2(S(8.f), S(5.f));
    s_Style.ScrollbarSize = S(9.f);
    s_Style.GrabMinSize = S(24.f);

    ImVec4* c = s_Style.Colors;
    const ImVec4 s_None(0.f, 0.f, 0.f, 0.f);
    c[ImGuiCol_Text] = c_Paper;
    c[ImGuiCol_TextDisabled] = c_Muted;
    c[ImGuiCol_WindowBg] = c_Back;
    c[ImGuiCol_ChildBg] = s_None;
    c[ImGuiCol_PopupBg] = c_Raised;
    c[ImGuiCol_Border] = c_Line;
    c[ImGuiCol_FrameBg] = c_Raised;
    c[ImGuiCol_FrameBgHovered] = c_RaisedHi;
    c[ImGuiCol_FrameBgActive] = c_RaisedHi;
    c[ImGuiCol_TitleBg] = c[ImGuiCol_TitleBgActive] = c[ImGuiCol_TitleBgCollapsed] = c_Bar;
    c[ImGuiCol_ScrollbarBg] = s_None;
    c[ImGuiCol_ScrollbarGrab] = c_Raised;
    c[ImGuiCol_ScrollbarGrabHovered] = c[ImGuiCol_ScrollbarGrabActive] = c_RaisedHi;
    c[ImGuiCol_CheckMark] = g_Good;
    c[ImGuiCol_SliderGrab] = c[ImGuiCol_SliderGrabActive] = c_Paper;
    c[ImGuiCol_Button] = c_Raised;
    c[ImGuiCol_ButtonHovered] = c[ImGuiCol_ButtonActive] = c_RaisedHi;
    c[ImGuiCol_Header] = c_Raised;
    c[ImGuiCol_HeaderHovered] = c[ImGuiCol_HeaderActive] = c_RaisedHi;
    c[ImGuiCol_Separator] = c_Line;
    c[ImGuiCol_ResizeGrip] = c_Raised;
    c[ImGuiCol_ResizeGripHovered] = c[ImGuiCol_ResizeGripActive] = c_RaisedHi;
    c[ImGuiCol_TextSelectedBg] = ImVec4(g_Good.x, g_Good.y, g_Good.z, 0.35f);
    c[ImGuiCol_PlotLines] = g_Good;
    c[ImGuiCol_NavCursor] = c_Paper;
}

void PopTheme() {
    if (g_Pushed)
        ImGui::GetStyle() = g_Saved;

    g_Pushed = false;
}

// ---- Type ---------------------------------------------------------------------------------------

std::string Upper(const std::string& p_Text) {
    std::string s_Out = p_Text;

    for (char& c : s_Out)
        if (c >= 'a' && c <= 'z')
            c = static_cast<char>(c - 'a' + 'A');

    return s_Out;
}

float SpacedWidth(ImFont* p_Font, float p_Size, const std::string& p_Text, float p_Spacing) {
    float s_Width = 0.f;
    int s_Count = 0;

    for (size_t i = 0; i < p_Text.size();) {
        const int s_Len = CharLength(static_cast<unsigned char>(p_Text[i]));
        s_Width += p_Font->CalcTextSizeA(p_Size, FLT_MAX, 0.f, p_Text.c_str() + i, p_Text.c_str() + std::min(p_Text.size(), i + s_Len)).x;
        i += s_Len;
        ++s_Count;
    }

    return s_Width + p_Spacing * std::max(0, s_Count - 1);
}

void SpacedText(ImDrawList* p_List, ImFont* p_Font, float p_Size, ImVec2 p_At, ImU32 p_Colour, const std::string& p_Text, float p_Spacing) {
    float s_X = p_At.x;

    for (size_t i = 0; i < p_Text.size();) {
        const int s_Len = CharLength(static_cast<unsigned char>(p_Text[i]));
        const char* s_Begin = p_Text.c_str() + i;
        const char* s_End = p_Text.c_str() + std::min(p_Text.size(), i + s_Len);
        p_List->AddText(p_Font, p_Size, ImVec2(s_X, p_At.y), p_Colour, s_Begin, s_End);
        s_X += p_Font->CalcTextSizeA(p_Size, FLT_MAX, 0.f, s_Begin, s_End).x + p_Spacing;
        i += s_Len;
    }
}

float TextWidth(Weight p_Weight, float p_Size, const char* p_Text) { return Font(p_Weight)->CalcTextSizeA(FontPx(p_Size), FLT_MAX, 0.f, p_Text).x; }

void Line(ImDrawList* p_List, Weight p_Weight, float p_Size, ImVec2 p_At, ImU32 p_Colour, const std::string& p_Text, float p_Width) {
    ImFont* s_Font = Font(p_Weight);
    const float s_Px = FontPx(p_Size);
    p_At = ImVec2(std::floor(p_At.x), std::floor(p_At.y));
    std::string s_Text = p_Text;

    if (p_Width > 0.f && s_Font->CalcTextSizeA(s_Px, FLT_MAX, 0.f, s_Text.c_str()).x > p_Width) {
        while (!s_Text.empty() && s_Font->CalcTextSizeA(s_Px, FLT_MAX, 0.f, (s_Text + "...").c_str()).x > p_Width) {
            // (A whole letter: the bytes after its first are 10xxxxxx.)
            while (s_Text.size() > 1 && (static_cast<unsigned char>(s_Text.back()) & 0xC0) == 0x80)
                s_Text.pop_back();

            s_Text.pop_back();
        }

        s_Text += "...";
    }

    p_List->AddText(s_Font, s_Px, p_At, p_Colour, s_Text.c_str());
}

std::vector<std::string> Wrap(ImFont* p_Font, float p_Size, const std::string& p_Text, float p_Width) {
    std::vector<std::string> s_Lines;
    const auto Width = [&](const std::string& t) { return p_Font->CalcTextSizeA(p_Size, FLT_MAX, 0.f, t.c_str()).x; };

    for (size_t s_From = 0; s_From <= p_Text.size();) {
        const size_t s_To = std::min(p_Text.find('\n', s_From), p_Text.size());
        const std::string s_Whole = p_Text.substr(s_From, s_To - s_From);
        s_From = s_To + 1;
        std::string s_Line;

        for (size_t i = 0; i < s_Whole.size();) {
            const size_t s_End = std::min(s_Whole.find(' ', i), s_Whole.size());
            std::string s_Word = s_Whole.substr(i, s_End - i);
            i = s_End + 1;
            const std::string s_Try = s_Line.empty() ? s_Word : s_Line + " " + s_Word;

            if (Width(s_Try) <= p_Width) {
                s_Line = s_Try;
                continue;
            }

            if (!s_Line.empty())
                s_Lines.push_back(s_Line);

            // A word wider than a whole line: as much of it as fits, then the rest.
            while (Width(s_Word) > p_Width && s_Word.size() > 1) {
                size_t n = s_Word.size() - 1;

                while (n > 1 && (Width(s_Word.substr(0, n)) > p_Width || (static_cast<unsigned char>(s_Word[n]) & 0xC0) == 0x80))
                    --n;

                s_Lines.push_back(s_Word.substr(0, n));
                s_Word = s_Word.substr(n);
            }

            s_Line = s_Word;
        }

        if (!s_Line.empty() || s_Whole.empty())
            s_Lines.push_back(s_Line);
    }

    return s_Lines;
}

void Heading(const char* p_Text) {
    const ImVec2 s_At = ImGui::GetCursorScreenPos();
    const Label l = Measure(p_Text, Weight::Bold, 0.94f);
    const float s_H = FontPx(0.94f) + S(6.f);
    Draw(ImGui::GetWindowDrawList(), l, s_At.x, s_At.y + s_H * 0.5f, Col(c_Paper), Col(c_Muted));
    ImGui::Dummy(ImVec2(l.width, s_H));
}

namespace {
    // Wrapped lines with some air between them (ImGui's own touch).
    void Wrapped(const ImVec4& p_Colour, Weight p_Weight, float p_Size, const char* p_Text) {
        const float s_Width = std::max(S(40.f), ImGui::GetContentRegionAvail().x);
        const float s_Px = FontPx(p_Size), s_LineH = std::floor(s_Px * 1.32f + 0.5f);
        const std::vector<std::string> s_Lines = Wrap(Font(p_Weight), s_Px, p_Text, s_Width);
        const ImVec2 s_At = ImGui::GetCursorScreenPos();

        for (size_t i = 0; i < s_Lines.size(); ++i)
            Line(ImGui::GetWindowDrawList(), p_Weight, p_Size, ImVec2(s_At.x, s_At.y + s_LineH * static_cast<float>(i) + (s_LineH - s_Px) * 0.5f), Col(p_Colour), s_Lines[i]);

        ImGui::Dummy(ImVec2(s_Width, s_LineH * static_cast<float>(std::max<size_t>(1, s_Lines.size()))));
    }
}

#define KIT_FORMAT(p_Buffer, p_Format) \
    char p_Buffer[2048]; \
    va_list s_Args; \
    va_start(s_Args, p_Format); \
    vsnprintf(p_Buffer, sizeof(p_Buffer), p_Format, s_Args); \
    va_end(s_Args)

void Caption(const char* p_Format, ...) {
    KIT_FORMAT(s_Buffer, p_Format);
    Wrapped(c_Muted, Weight::Regular, 0.88f, s_Buffer);
}

void Text(const char* p_Format, ...) {
    KIT_FORMAT(s_Buffer, p_Format);
    Wrapped(c_Paper, Weight::Regular, 1.f, s_Buffer);
}

void Coloured(const ImVec4& p_Colour, const char* p_Format, ...) {
    KIT_FORMAT(s_Buffer, p_Format);
    Wrapped(p_Colour, Weight::Medium, 0.95f, s_Buffer);
}

// ---- Panels -------------------------------------------------------------------------------------

void BeginCard(const char* p_Id, float p_Width, float p_Height, const ImVec4* p_Accent) {
    ImGui::PushStyleColor(ImGuiCol_ChildBg, c_Card);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(16.f), S(12.f)));
    ImGui::BeginChild(p_Id, ImVec2(p_Width, p_Height), (p_Height > 0.f ? ImGuiChildFlags_None : ImGuiChildFlags_AutoResizeY) | ImGuiChildFlags_AlwaysUseWindowPadding,
        ImGuiWindowFlags_NoScrollbar);

    if (p_Accent) {
        const ImVec2 s_Pos = ImGui::GetWindowPos();
        const ImVec2 s_Size = ImGui::GetWindowSize();
        ImGui::GetWindowDrawList()->AddRectFilled(ImVec2(s_Pos.x, s_Pos.y + S(12.f)), ImVec2(s_Pos.x + S(3.f), s_Pos.y + s_Size.y - S(12.f)), Col(*p_Accent), S(2.f));
    }
}

void EndCard() {
    ImGui::EndChild();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();
}

void Gap(float p_Points) {
    // (The spacing between items is there already, before and after the Dummy: taken off.)
    ImGui::SetCursorPosY(ImGui::GetCursorPosY() + S(p_Points) - ImGui::GetStyle().ItemSpacing.y * 2.f);
    ImGui::Dummy(ImVec2(0.f, 0.f));
}

void Rule() {
    const ImVec2 s_At = ImGui::GetCursorScreenPos();
    const float s_Width = ImGui::GetContentRegionAvail().x;
    ImGui::GetWindowDrawList()->AddLine(ImVec2(s_At.x, s_At.y + S(2.f)), ImVec2(s_At.x + s_Width, s_At.y + S(2.f)), Col(c_Line));
    ImGui::Dummy(ImVec2(s_Width, S(4.f)));
}

// ---- Controls -----------------------------------------------------------------------------------

bool Button(const char* p_Label, Style p_Style, float p_Width, float p_Height, bool p_Enabled) {
    const Label l = Measure(Visible(p_Label), Weight::Medium, 0.97f);
    const float s_H = p_Height > 0.f ? p_Height : S(36.f);
    const float s_W = p_Width > 0.f ? p_Width : p_Width < 0.f ? std::max(S(40.f), ImGui::GetContentRegionAvail().x) : l.width + S(p_Style == Style::Ghost ? 20.f : 30.f);
    ImGui::PushID(p_Label);
    const Hit h = Press("##kit", ImVec2(s_W, s_H), p_Enabled);
    ImGui::PopID();
    const float s_Alpha = p_Enabled ? (h.held ? 0.85f : 1.f) : 0.4f;
    ImDrawList* s_List = ImGui::GetWindowDrawList();
    ImVec4 s_Words = c_Paper;

    switch (p_Style) {
        case Style::Primary:
            s_List->AddRectFilled(h.min, h.max, Col(h.hovered ? c_RedHi : c_Red, s_Alpha), S(7.f));
            s_Words = ImVec4(1.f, 1.f, 1.f, 1.f);
            break;
        case Style::Secondary: s_List->AddRectFilled(h.min, h.max, Col(h.hovered ? c_RaisedHi : c_Raised, s_Alpha), S(7.f)); break;
        case Style::Ghost:
            s_Words = h.hovered ? c_Paper : c_Muted;

            if (h.hovered)
                s_List->AddRectFilled(h.min, h.max, Col(c_Raised, 0.7f), S(7.f));
            break;
        case Style::Danger:
            s_Words = c_Bad;
            s_List->AddRectFilled(h.min, h.max, Col(h.hovered ? c_RaisedHi : c_Raised, h.hovered ? s_Alpha : 0.f), S(7.f));
            break;
    }

    // Too long for it: the words smaller, then without the icon.
    Label d = l;

    if (const float s_Room = s_W - S(12.f); d.width > s_Room) {
        d = Measure(Visible(p_Label), Weight::Medium, std::max(0.8f, 0.97f * s_Room / l.width));

        if (d.width > s_Room && !d.words.empty())
            d = Measure(d.words, Weight::Medium, std::max(0.75f, 0.97f * s_Room / l.width));
    }

    Draw(s_List, d, h.min.x + (s_W - d.width) * 0.5f, h.min.y + s_H * 0.5f, Col(s_Words, s_Alpha), Col(s_Words, s_Alpha * 0.9f));
    return h.clicked;
}

bool Tile(const char* p_Id, const char* p_Icon, const char* p_Title, const char* p_Line, ImVec2 p_Size, bool p_Primary, bool p_Enabled) {
    ImGui::PushID(p_Id);
    const Hit h = Press("##tile", p_Size, p_Enabled);
    ImGui::PopID();
    const float s_Alpha = p_Enabled ? 1.f : 0.4f;
    ImDrawList* s_List = ImGui::GetWindowDrawList();
    s_List->AddRectFilled(h.min, h.max, Col(p_Primary ? (h.hovered ? c_RedHi : c_Red) : h.hovered ? c_RaisedHi : c_Raised, s_Alpha), S(9.f));
    const float s_Pad = S(16.f);
    const float s_IconSize = FontPx(1.7f);
    const float s_Mid = (h.min.y + h.max.y) * 0.5f;
    const ImVec4 s_White(1.f, 1.f, 1.f, 1.f);
    s_List->AddText(Font(Weight::Regular), s_IconSize, ImVec2(h.min.x + s_Pad, s_Mid - s_IconSize * c_IconMid), Col(p_Primary ? s_White : c_Paper, s_Alpha), p_Icon);
    const float s_X = h.min.x + s_Pad + s_IconSize + S(12.f);
    const float s_Room = h.max.x - s_X - S(10.f);
    Line(s_List, Weight::Bold, 1.12f, ImVec2(s_X, s_Mid - FontPx(1.12f) - S(1.f)), Col(p_Primary ? s_White : c_Paper, s_Alpha), p_Title, s_Room);
    Line(s_List, Weight::Regular, 0.86f, ImVec2(s_X, s_Mid + S(3.f)), Col(p_Primary ? ImVec4(1.f, 0.90f, 0.90f, 1.f) : c_Muted, s_Alpha), p_Line, s_Room);
    return h.clicked;
}

bool Tab(const char* p_Icon, const char* p_Label, bool p_Selected, int p_Badge, float p_Height, bool p_Short) {
    const Label l = Measure(p_Short ? std::string(p_Icon) : std::string(p_Icon) + " " + p_Label, p_Selected ? Weight::Bold : Weight::Medium, p_Short ? 1.05f : 0.97f);
    const std::string s_Count = p_Badge > 99 ? "99+" : std::to_string(p_Badge);
    const float s_BadgeW = p_Badge > 0 ? std::max(S(18.f), TextWidth(Weight::Bold, 0.74f, s_Count.c_str()) + S(9.f)) : 0.f;
    ImGui::PushID(p_Label);
    const Hit h = Press("##tab", ImVec2(l.width + S(24.f) + (p_Badge > 0 ? s_BadgeW + S(6.f) : 0.f), p_Height), true);
    ImGui::PopID();
    ImDrawList* s_List = ImGui::GetWindowDrawList();
    const float s_Mid = (h.min.y + h.max.y) * 0.5f;

    if (p_Selected || h.hovered)
        s_List->AddRectFilled(ImVec2(h.min.x, s_Mid - S(17.f)), ImVec2(h.max.x, s_Mid + S(17.f)), Col(c_Raised, p_Selected ? 1.f : 0.5f), S(8.f));

    Draw(s_List, l, h.min.x + S(12.f), s_Mid, Col(p_Selected || h.hovered ? c_Paper : c_Muted), Col(p_Selected ? c_RedHi : h.hovered ? c_Paper : c_Muted));

    if (p_Badge > 0) {
        const float s_X = h.max.x - S(10.f) - s_BadgeW;
        s_List->AddRectFilled(ImVec2(s_X, s_Mid - S(9.f)), ImVec2(s_X + s_BadgeW, s_Mid + S(9.f)), Col(c_Red), S(9.f));
        Line(s_List, Weight::Bold, 0.74f, ImVec2(s_X + (s_BadgeW - TextWidth(Weight::Bold, 0.74f, s_Count.c_str())) * 0.5f, s_Mid - FontPx(0.74f) * 0.5f), Col(ImVec4(1.f, 1.f, 1.f, 1.f)), s_Count);
    }

    if (p_Short && h.hovered)
        ImGui::SetTooltip("%s", p_Label);

    return h.clicked;
}

bool ListItem(const char* p_Icon, const char* p_Label, bool p_Selected) {
    ImGui::PushID(p_Label);
    const Hit h = Press("##list", ImVec2(ImGui::GetContentRegionAvail().x, S(36.f)), true);
    ImGui::PopID();
    ImDrawList* s_List = ImGui::GetWindowDrawList();
    const float s_Mid = (h.min.y + h.max.y) * 0.5f;

    if (p_Selected || h.hovered)
        s_List->AddRectFilled(h.min, h.max, Col(c_Raised, p_Selected ? 1.f : 0.5f), S(8.f));

    if (p_Selected)
        s_List->AddRectFilled(ImVec2(h.min.x, s_Mid - S(9.f)), ImVec2(h.min.x + S(3.f), s_Mid + S(9.f)), Col(c_RedHi), S(2.f));

    const Label s_Icon = Measure(p_Icon, Weight::Regular, 1.f);
    Draw(s_List, s_Icon, h.min.x + S(12.f), s_Mid, 0, Col(p_Selected ? c_Paper : c_Muted));
    Line(s_List, p_Selected ? Weight::Bold : Weight::Medium, 0.95f, ImVec2(h.min.x + S(38.f), s_Mid - FontPx(0.95f) * 0.5f), Col(p_Selected || h.hovered ? c_Paper : c_Muted), p_Label,
        h.max.x - h.min.x - S(44.f));
    return h.clicked;
}

bool Switch(const char* p_Label, const char* p_Hint, bool* p_Value, bool p_Enabled) {
    const float s_W = ImGui::GetContentRegionAvail().x;
    const float s_H = RowHeight(p_Hint);
    ImGui::PushID(p_Label);
    const Hit h = Press("##switch", ImVec2(s_W, s_H), p_Enabled);
    ImGui::PopID();

    if (h.clicked)
        *p_Value = !*p_Value;

    ImDrawList* s_List = ImGui::GetWindowDrawList();
    const float s_Alpha = p_Enabled ? 1.f : 0.4f;

    if (h.hovered)
        s_List->AddRectFilled(ImVec2(h.min.x - S(8.f), h.min.y), ImVec2(h.max.x + S(8.f), h.max.y), Col(c_Raised, 0.55f), S(7.f));

    const float s_TrackW = S(38.f), s_TrackH = S(21.f);
    RowWords(h.min, s_H, s_W - s_TrackW - S(12.f), p_Label, p_Hint, s_Alpha);
    const ImVec2 s_Track(h.max.x - s_TrackW, h.min.y + (s_H - s_TrackH) * 0.5f);
    s_List->AddRectFilled(s_Track, ImVec2(s_Track.x + s_TrackW, s_Track.y + s_TrackH), Col(*p_Value ? g_Good : c_RaisedHi, s_Alpha), s_TrackH * 0.5f);
    const float s_R = s_TrackH * 0.5f - S(3.f);
    const float s_X = *p_Value ? s_Track.x + s_TrackW - s_TrackH * 0.5f : s_Track.x + s_TrackH * 0.5f;
    s_List->AddCircleFilled(ImVec2(s_X, s_Track.y + s_TrackH * 0.5f), s_R, Col(*p_Value ? ImVec4(1.f, 1.f, 1.f, 1.f) : c_Muted, s_Alpha), 24);
    return h.clicked;
}

void BeginRow(const char* p_Label, const char* p_Hint, float p_ControlWidth) {
    const ImVec2 s_At = ImGui::GetCursorScreenPos();
    const float s_W = ImGui::GetContentRegionAvail().x;
    const float s_H = RowHeight(p_Hint);
    RowWords(s_At, s_H, s_W - p_ControlWidth - S(12.f), p_Label, p_Hint, 1.f);
    g_RowEnd = ImVec2(s_At.x, s_At.y + s_H);
    ImGui::SetCursorScreenPos(ImVec2(s_At.x + s_W - p_ControlWidth, s_At.y + std::floor((s_H - S(28.f)) * 0.5f)));
}

void EndRow() {
    ImGui::SetCursorScreenPos(ImVec2(g_RowEnd.x, g_RowEnd.y));
    ImGui::Dummy(ImVec2(0.f, 0.f));
    // (The Dummy's own spacing under the row, as after any other item.)
}

bool Stepper(const char* p_Label, const char* p_Hint, float* p_Value, float p_Min, float p_Max, float p_Step, const char* p_Format, float p_Shown) {
    char s_Text[32];
    std::snprintf(s_Text, sizeof(s_Text), p_Format, static_cast<double>(*p_Value * p_Shown));
    const int s_Step = Steps(p_Label, p_Hint, s_Text, S(64.f), *p_Value > p_Min + p_Step * 0.01f, *p_Value < p_Max - p_Step * 0.01f, ICON_MD_REMOVE, ICON_MD_ADD);

    if (!s_Step)
        return false;

    // On whole steps, whatever it was.
    *p_Value = std::clamp(std::floor((*p_Value + p_Step * static_cast<float>(s_Step)) / p_Step + 0.5f) * p_Step, p_Min, p_Max);
    return true;
}

bool Stepper(const char* p_Label, const char* p_Hint, int* p_Value, int p_Min, int p_Max, int p_Step, const char* p_Format) {
    char s_Text[32];
    std::snprintf(s_Text, sizeof(s_Text), p_Format, *p_Value);
    const int s_Step = Steps(p_Label, p_Hint, s_Text, S(64.f), *p_Value > p_Min, *p_Value < p_Max, ICON_MD_REMOVE, ICON_MD_ADD);

    if (!s_Step)
        return false;

    *p_Value = std::clamp(*p_Value + p_Step * s_Step, p_Min, p_Max);
    return true;
}

bool Choice(const char* p_Label, const char* p_Hint, int* p_Value, const char* const* p_Words, int p_Count) {
    float s_W = 0.f;

    for (int i = 0; i < p_Count; ++i)
        s_W = std::max(s_W, TextWidth(Weight::Medium, 0.95f, p_Words[i]));

    const int s_Is = std::clamp(*p_Value, 0, p_Count - 1);
    const int s_Step = Steps(p_Label, p_Hint, p_Words[s_Is], s_W + S(18.f), true, true, ICON_MD_CHEVRON_LEFT, ICON_MD_CHEVRON_RIGHT);

    if (!s_Step)
        return false;

    *p_Value = (s_Is + s_Step + p_Count) % p_Count;
    return true;
}

void Pill(const char* p_Text, const ImVec4& p_Colour) {
    const float s_H = S(23.f);
    const float s_W = TextWidth(Weight::Medium, 0.84f, p_Text) + S(28.f);
    const ImVec2 s_At = ImGui::GetCursorScreenPos();
    ImDrawList* s_List = ImGui::GetWindowDrawList();
    s_List->AddRectFilled(s_At, ImVec2(s_At.x + s_W, s_At.y + s_H), Col(p_Colour, 0.15f), s_H * 0.5f);
    s_List->AddCircleFilled(ImVec2(s_At.x + S(12.f), s_At.y + s_H * 0.5f), S(3.5f), Col(p_Colour), 16);
    Line(s_List, Weight::Medium, 0.84f, ImVec2(s_At.x + S(20.f), s_At.y + (s_H - FontPx(0.84f)) * 0.5f), Col(p_Colour), p_Text);
    ImGui::Dummy(ImVec2(s_W, s_H));
}

void KeyCap(const char* p_Key, bool p_Wrong) {
    const float s_Text = TextWidth(Weight::Medium, 0.86f, p_Key);
    const float s_W = std::max(s_Text + S(16.f), S(28.f)), s_H = S(24.f);
    const ImVec2 s_At = ImGui::GetCursorScreenPos();
    ImDrawList* s_List = ImGui::GetWindowDrawList();
    s_List->AddRectFilled(s_At, ImVec2(s_At.x + s_W, s_At.y + s_H), Col(c_RaisedHi), S(5.f));
    s_List->AddRectFilled(s_At, ImVec2(s_At.x + s_W, s_At.y + s_H - S(3.f)), Col(c_Raised), S(5.f));
    Line(s_List, Weight::Medium, 0.86f, ImVec2(s_At.x + (s_W - s_Text) * 0.5f, s_At.y + (s_H - S(3.f) - FontPx(0.86f)) * 0.5f), Col(p_Wrong ? c_Bad : c_Paper), p_Key);
    ImGui::Dummy(ImVec2(s_W, s_H));
}
}
