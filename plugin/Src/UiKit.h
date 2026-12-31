#pragma once

// HITMAN Co-op's look, made to be easy on the eyes: soft charcoal panels with rounded corners, warm off-white
// words in sentence case, one quiet red for what matters, green for "on". Everything the co-op menu and the
// display over the game draw goes through these, so the whole mod looks like one thing. (Rebuilt in 0.15.0 sync
// fix 28.)
//
// Sizes: everything is measured from the size of the body text, which follows the screen (or the half of it a
// split-screen player has). The mod loader shrinks ImGui's own text with the window's height (to 11 pixels in half
// of a 1440p screen) and leaves what is drawn by hand alone, so half the menu was tiny and the other half too big.
// Kit undoes that: Kit::PushFont and Kit::S are real pixels, whatever the loader does.
#include <imgui.h>

#include <string>
#include <vector>

namespace Kit {
    // ---- Colours -------------------------------------------------------------------------------
    inline const ImVec4 c_Red(0.80f, 0.26f, 0.29f, 1.f);       // HITMAN's red, softened: the main button, a mark or two
    inline const ImVec4 c_RedHi(0.87f, 0.34f, 0.37f, 1.f);     // ... under the cursor
    inline const ImVec4 c_Back(0.086f, 0.094f, 0.110f, 1.f);   // the window
    inline const ImVec4 c_Bar(0.066f, 0.073f, 0.086f, 1.f);    // its top bar
    inline const ImVec4 c_Card(0.122f, 0.133f, 0.153f, 1.f);   // panels on it
    inline const ImVec4 c_Raised(0.172f, 0.187f, 0.214f, 1.f); // buttons, fields
    inline const ImVec4 c_RaisedHi(0.232f, 0.251f, 0.285f, 1.f);
    inline const ImVec4 c_Line(1.f, 1.f, 1.f, 0.07f);
    inline const ImVec4 c_Paper(0.918f, 0.906f, 0.882f, 1.f);  // words
    inline const ImVec4 c_Muted(0.660f, 0.680f, 0.715f, 1.f);  // secondary words
    inline const ImVec4 c_Faint(0.475f, 0.500f, 0.540f, 1.f);  // hints, what is off
    inline const ImVec4 c_Gold(0.900f, 0.735f, 0.390f, 1.f);   // codes, waiting
    inline const ImVec4 c_Partner(0.730f, 0.625f, 0.940f, 1.f); // the partner: purple, as their Instinct glow
    inline const ImVec4 c_Good(0.440f, 0.765f, 0.560f, 1.f);   // on, fine
    inline const ImVec4 c_Warn(0.910f, 0.620f, 0.320f, 1.f);
    inline const ImVec4 c_Bad(0.915f, 0.450f, 0.450f, 1.f);
    inline const ImVec4 c_Chat(0.520f, 0.760f, 0.920f, 1.f);

    ImU32 Col(const ImVec4& p_Colour, float p_Alpha = 1.f);

    // ---- Scale and fonts -----------------------------------------------------------------------
    // Once a frame, first: how big things are on this screen, and what the loader does to text.
    void BeginFrame();
    // The body text's size in real pixels on this screen (before the player's own text size).
    float Body();
    // The player's own text size (Settings), used by every size below.
    void SetScale(float p_Scale);
    float Scale();
    float S(float p_Points); // real pixels; the body text is 16 points

    enum class Weight { Light, Regular, Medium, Bold, Black };
    ImFont* Font(Weight p_Weight);
    // Pushes a font at a size relative to the body text (1).
    void PushFont(Weight p_Weight, float p_Size = 1.f);
    void PopFont();
    float FontPx(float p_Size = 1.f); // the size PushFont gives, for what is drawn by hand

    // ---- The window's theme --------------------------------------------------------------------
    void PushTheme();
    void PopTheme();

    // ---- Type ----------------------------------------------------------------------------------
    std::string Upper(const std::string& p_Text);
    float SpacedWidth(ImFont* p_Font, float p_Size, const std::string& p_Text, float p_Spacing);
    void SpacedText(ImDrawList* p_List, ImFont* p_Font, float p_Size, ImVec2 p_At, ImU32 p_Colour, const std::string& p_Text, float p_Spacing);
    float TextWidth(Weight p_Weight, float p_Size, const char* p_Text);
    // One line drawn at a place, cut off with "..." at p_Width (0: as long as it is).
    void Line(ImDrawList* p_List, Weight p_Weight, float p_Size, ImVec2 p_At, ImU32 p_Colour, const std::string& p_Text, float p_Width = 0.f);

    // Lines of at most p_Width pixels, broken between words (a longer word between letters) and at line ends.
    std::vector<std::string> Wrap(ImFont* p_Font, float p_Size, const std::string& p_Text, float p_Width);

    void Heading(const char* p_Text);           // over a group in a card
    void Caption(const char* p_Format, ...);    // quieter, wrapped
    void Text(const char* p_Format, ...);       // body, wrapped
    void Coloured(const ImVec4& p_Colour, const char* p_Format, ...); // body in a colour, wrapped

    // ---- Panels --------------------------------------------------------------------------------
    // A card as wide as asked (0: the rest of the line), as high as what is in it (or p_Height).
    void BeginCard(const char* p_Id, float p_Width = 0.f, float p_Height = 0.f, const ImVec4* p_Accent = nullptr);
    void EndCard();
    void Gap(float p_Points = 10.f);
    void Rule();

    // ---- Controls ------------------------------------------------------------------------------
    enum class Style {
        Primary,   // red: the one thing to do here
        Secondary, // a quiet button
        Ghost,     // words only
        Danger,    // red words
    };
    // Width 0: fits its label; -1: the rest of the line. "##id" works as in ImGui.
    bool Button(const char* p_Label, Style p_Style = Style::Secondary, float p_Width = 0.f, float p_Height = 0.f, bool p_Enabled = true);
    // A big button with an icon, a title and a line under it.
    bool Tile(const char* p_Id, const char* p_Icon, const char* p_Title, const char* p_Line, ImVec2 p_Size, bool p_Primary = false, bool p_Enabled = true);
    // A page's name in the top bar. A badge (unread count) if > 0; only the icon when p_Short.
    bool Tab(const char* p_Icon, const char* p_Label, bool p_Selected, int p_Badge, float p_Height, bool p_Short);
    // An entry of a list on the left.
    bool ListItem(const char* p_Icon, const char* p_Label, bool p_Selected);

    // Rows for settings: the words on the left (a quieter line under them, if any), the control on the right. The
    // whole row can be clicked. True when the value changed.
    bool Switch(const char* p_Label, const char* p_Hint, bool* p_Value, bool p_Enabled = true);
    // Minus, the value, plus.
    bool Stepper(const char* p_Label, const char* p_Hint, float* p_Value, float p_Min, float p_Max, float p_Step, const char* p_Format, float p_Shown = 1.f);
    bool Stepper(const char* p_Label, const char* p_Hint, int* p_Value, int p_Min, int p_Max, int p_Step, const char* p_Format);
    // One of a few words: < word >.
    bool Choice(const char* p_Label, const char* p_Hint, int* p_Value, const char* const* p_Words, int p_Count);
    // The words of such a row, with the space for a control of p_ControlWidth on its right (the cursor is left
    // there). EndRow after it.
    void BeginRow(const char* p_Label, const char* p_Hint, float p_ControlWidth);
    void EndRow();

    // Status, small: a dot and a word on a tint.
    void Pill(const char* p_Text, const ImVec4& p_Colour);
    void KeyCap(const char* p_Key, bool p_Wrong = false);
    // Colours for good and on (blue for colour-blind players).
    void SetGood(const ImVec4& p_Colour);
}
